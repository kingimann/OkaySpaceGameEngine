// OkayBackend: the one layer the programs use to reach online services (docs/platform/okay_backend.md). Entry header.
//
//   Transport.hpp  Request / Response, and where requests go (the network, a test hook, a recorder)
//   Auth.hpp       the Auth calls every provider answers, Result / Session, reading a token's claims
//   Database.hpp   the Database calls: Query (select, filters, order, limit, insert / upsert / update / delete) and Rpc
//   Storage.hpp    the Storage calls: upload, public read, list, remove, public address
//   Functions.hpp  the Functions calls: a server function with a JSON body
//   Supabase.hpp   the Supabase provider: the production backend, sending exactly the requests the programs always sent
//   Aws.hpp        the AWS provider (round 1 of the move: Storage on Amazon S3 with CloudFront; section 20 of the design)
//
// This file also picks the provider from configuration, so switching needs no change to the programs:
//   OKAY_BACKEND (environment variable) or "provider" in <config folder>/backend.json: "supabase", "local" or "auto".
//   Per service (the move to AWS, one service at a time): "storage", "functions", "database", "auth", each "supabase", "aws" or
//   "both", and the public AWS addresses under "aws" (LoadServices below). Built in from config/backend.json at configure time,
//   then <config folder>/backend.json, then OKAY_BACKEND_STORAGE / _FUNCTIONS / _DATABASE / _AUTH. Every default is "supabase".
//   The environment variable wins over the file. Nothing set (or an unknown word) means "auto", which keeps the rule the
//   programs always used: a configured address and key mean Supabase (the default every release ships with), no address
//   means the on-device accounts. "local" is today's on-device accounts; the Local backend proper comes in round 9.
//
// Header-only like the account service, and free of <mutex> / <thread> (CLAUDE.md rule 21a).
#pragma once

#include "okay/Backend/Transport.hpp"
#include "okay/Backend/Auth.hpp"
#include "okay/Backend/Database.hpp"
#include "okay/Backend/Functions.hpp"
#include "okay/Backend/Storage.hpp"
#include "okay/Backend/Supabase.hpp"
#include "okay/Backend/Aws.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"   // detail::JsonField (reading backend.json)

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>

namespace okay::backend {

/// Which provider serves the programs.
enum class ProviderKind { Auto, Supabase, Local };

inline const char* ProviderKindName(ProviderKind k) {
    switch (k) {
        case ProviderKind::Supabase: return "supabase";
        case ProviderKind::Local:    return "local";
        default:                     return "auto";
    }
}

/// "supabase", "local" or "auto" in any letter case, spaces and line ends around it ignored. Anything else is Auto, so a
/// typo never knocks a program off the production backend.
inline ProviderKind ParseProviderKind(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    s.erase(0, i);
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    if (s == "supabase") return ProviderKind::Supabase;
    if (s == "local") return ProviderKind::Local;
    return ProviderKind::Auto;
}

/// The backend configuration in force, and where the choice came from ("OKAY_BACKEND", "backend.json" or "default").
struct Config {
    ProviderKind provider = ProviderKind::Auto;
    std::string  source = "default";
};

/// Read the configuration: `envValue` (the OKAY_BACKEND variable, null when unset) wins; then "provider" in
/// `configDir`/backend.json; then Auto. A file over 64 KiB is not read (it is a few lines). Never throws.
inline Config LoadConfig(const std::filesystem::path& configDir, const char* envValue) {
    Config c;
    if (envValue && *envValue) {
        c.provider = ParseProviderKind(envValue);
        c.source = "OKAY_BACKEND";
        return c;
    }
    if (configDir.empty()) return c;
    std::error_code ec;
    const std::filesystem::path file = configDir / "backend.json";
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > 64 * 1024) return c;
    std::ifstream f(file, std::ios::binary);
    if (!f) return c;
    std::stringstream ss; ss << f.rdbuf();
    const std::string value = okay::account::detail::JsonField(ss.str(), "provider");
    if (value.empty()) return c;
    c.provider = ParseProviderKind(value);
    c.source = "backend.json";
    return c;
}

/// LoadConfig with the real OKAY_BACKEND variable.
inline Config LoadConfig(const std::filesystem::path& configDir) {
    return LoadConfig(configDir, std::getenv("OKAY_BACKEND"));
}

// ---- Per-service switch (the move to AWS, docs/platform/okay_backend.md section 20) ------------------------------------------

/// Where one service is served from. Both: the migration mode (writes go to both, reads try AWS first and fall back to Supabase).
enum class ServiceMode { Supabase, Aws, Both };

inline const char* ServiceModeName(ServiceMode m) {
    switch (m) {
        case ServiceMode::Aws:  return "aws";
        case ServiceMode::Both: return "both";
        default:                return "supabase";
    }
}
/// "supabase", "aws" or "both" in any letter case (spaces around ignored); false for anything else, which leaves the service
/// where it was: a typo never moves a service off Supabase.
inline bool ParseServiceMode(std::string s, ServiceMode& out) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    s.erase(0, i);
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    if (s == "supabase") { out = ServiceMode::Supabase; return true; }
    if (s == "aws")      { out = ServiceMode::Aws;      return true; }
    if (s == "both")     { out = ServiceMode::Both;     return true; }
    return false;
}

/// The four services' switches and the public AWS addresses (config/backend.json; never a key).
struct Services {
    ServiceMode storage = ServiceMode::Supabase, functions = ServiceMode::Supabase, database = ServiceMode::Supabase,
                auth = ServiceMode::Supabase;
    aws::S3Config aws;
    std::string presignFunction = "storage-presign";   ///< the server function that signs a program's S3 request
    std::vector<std::string> sources;                  ///< where settings came from, in order ("built in", "backend.json", "OKAY_BACKEND_STORAGE")

    /// The mode a service really runs in: "aws" and "both" need the AWS side to exist. Storage needs the region and the public
    /// bucket; Functions, Database and Auth have no AWS side yet (rounds 2 to 4), so they stay on Supabase whatever is set.
    ServiceMode Effective(const std::string& service) const {
        if (service == "storage") return aws.Ready() ? storage : ServiceMode::Supabase;
        return ServiceMode::Supabase;
    }
    ServiceMode Wanted(const std::string& service) const {
        if (service == "storage") return storage;
        if (service == "functions") return functions;
        if (service == "database") return database;
        if (service == "auth") return auth;
        return ServiceMode::Supabase;
    }
};

namespace detail {
inline ServiceMode* ServiceSlot(Services& s, const std::string& name) {
    if (name == "storage") return &s.storage;
    if (name == "functions") return &s.functions;
    if (name == "database") return &s.database;
    if (name == "auth") return &s.auth;
    return nullptr;
}
inline std::string* AwsSlot(Services& s, const std::string& name) {
    if (name == "region") return &s.aws.region;
    if (name == "publicBucket") return &s.aws.publicBucket;
    if (name == "privateBucket") return &s.aws.privateBucket;
    if (name == "avatarsBucket") return &s.aws.avatarsBucket;
    if (name == "cdn") return &s.aws.cdn;
    if (name == "endpoint") return &s.aws.endpoint;
    if (name == "presignFunction") return &s.presignFunction;
    return nullptr;
}
/// A public address or name from the file: plain characters only (letters, digits, - . _ : /), so nothing odd ever ends up in
/// a URL or a header. Anything else is ignored.
inline bool PlainValue(const std::string& v) {
    if (v.size() > 256) return false;
    for (unsigned char c : v)
        if (!(std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == ':' || c == '/')) return false;
    return true;
}
} // namespace detail

/// Apply the JSON text of a backend.json ({"storage":"both", ..., "aws":{"region":..., "publicBucket":..., "cdn":...}}) over
/// `s`. Unknown words and keys are ignored (the service stays as it was). False when the text is not a JSON object.
inline bool ApplyServicesJson(const std::string& text, Services& s) {
    okay::json::Value v;
    okay::json::Limits lim;
    lim.maxBytes = 64 * 1024;
    lim.maxDepth = 8;
    if (!okay::json::Parse(text, v, nullptr, lim) || !v.IsObject()) return false;
    for (const auto& kv : v.object) {
        if (ServiceMode* slot = detail::ServiceSlot(s, kv.first)) {
            if (kv.second.IsString()) ParseServiceMode(kv.second.string, *slot);
        } else if (kv.first == "aws" && kv.second.IsObject()) {
            for (const auto& a : kv.second.object)
                if (std::string* f = detail::AwsSlot(s, a.first))
                    if (a.second.IsString() && detail::PlainValue(a.second.string)) *f = a.second.string;
        }
    }
    return true;
}
/// Apply the built-in text CMake makes from config/backend.json ("storage=both;region=us-east-1;publicBucket=...;cdn=...").
inline void ApplyServicesText(const std::string& text, Services& s) {
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t semi = text.find(';', i);
        if (semi == std::string::npos) semi = text.size();
        const std::string part = text.substr(i, semi - i);
        const std::size_t eq = part.find('=');
        if (eq != std::string::npos) {
            const std::string k = part.substr(0, eq), val = part.substr(eq + 1);
            if (ServiceMode* slot = detail::ServiceSlot(s, k)) ParseServiceMode(val, *slot);
            else if (std::string* f = detail::AwsSlot(s, k)) { if (detail::PlainValue(val)) *f = val; }
        }
        i = semi + 1;
    }
}

/// The built-in services text (config/backend.json at configure time), "" when the build has none.
inline const char* BuiltInServices() {
#ifdef OKAY_DEFAULT_BACKEND_SERVICES
    return OKAY_DEFAULT_BACKEND_SERVICES;
#else
    return "";
#endif
}

/// The services in force: every one "supabase", then the built-in text, then `configDir`/backend.json (a file over 64 KiB is
/// not read), then the environment (`env`, OKAY_BACKEND_STORAGE / _FUNCTIONS / _DATABASE / _AUTH). Never throws.
inline Services LoadServices(const std::filesystem::path& configDir, const std::string& builtIn,
                             const std::function<const char*(const char*)>& env) {
    Services s;
    if (!builtIn.empty()) { ApplyServicesText(builtIn, s); s.sources.push_back("built in"); }
    if (!configDir.empty()) {
        std::error_code ec;
        const std::filesystem::path file = configDir / "backend.json";
        const auto size = std::filesystem::file_size(file, ec);
        if (!ec && size <= 64 * 1024) {
            std::ifstream f(file, std::ios::binary);
            std::stringstream ss;
            if (f) ss << f.rdbuf();
            if (f && ApplyServicesJson(ss.str(), s)) s.sources.push_back("backend.json");
        }
    }
    if (env) {
        static const char* kVars[4][2] = {{"OKAY_BACKEND_STORAGE", "storage"}, {"OKAY_BACKEND_FUNCTIONS", "functions"},
                                         {"OKAY_BACKEND_DATABASE", "database"}, {"OKAY_BACKEND_AUTH", "auth"}};
        for (const auto& v : kVars) {
            const char* val = env(v[0]);
            if (val && *val && ParseServiceMode(val, *detail::ServiceSlot(s, v[1]))) s.sources.push_back(v[0]);
        }
    }
    return s;
}
/// LoadServices with the built-in text and the real environment.
inline Services LoadServices(const std::filesystem::path& configDir) {
    return LoadServices(configDir, BuiltInServices(), [](const char* n) { return (const char*)std::getenv(n); });
}

/// What happened to the second copy of a write in "both" mode (shared by copies of one StorageSwitch).
struct MirrorReport {
    int copied = 0, failed = 0;
    std::string lastError;
};

/// Storage that follows the storage switch. "supabase" and "aws" send every call to that one provider. "both" is the safe
/// migration mode:
///   writes (Upload, Remove, RemoveObject) go to Supabase first, and only when Supabase took them, to AWS too; the answer is
///     Supabase's (Supabase stays the record; a missed copy on AWS is counted in Mirror() and filled in by `okay backend
///     migrate storage`, which can be run again at any time);
///   object reads (ReadPublic, Read) try AWS first and fall back to Supabase when AWS has no answer or refuses;
///   List and PublicUrl stay on Supabase: a listing of a half-copied store would hide files, and a public address is stored
///     in rows (avatars, workshop listings, chat messages) that every launcher, old ones too, must keep reaching.
/// With no AWS side (not configured) every mode behaves as "supabase".
class StorageSwitch final : public Storage {
public:
    StorageSwitch(std::shared_ptr<Storage> supabaseSide, std::shared_ptr<Storage> awsSide, ServiceMode mode)
        : old_(std::move(supabaseSide)), new_(std::move(awsSide)), mode_(new_ ? mode : ServiceMode::Supabase),
          mirror_(std::make_shared<MirrorReport>()) {}

    ServiceMode Mode() const { return mode_; }
    const MirrorReport& Mirror() const { return *mirror_; }

    Response Upload(const std::string& bucket, const std::string& path, const std::string& localFile, const std::string& contentType,
                    const UploadOptions& options = {}) override {
        if (mode_ == ServiceMode::Aws) return new_->Upload(bucket, path, localFile, contentType, options);
        Response r = old_->Upload(bucket, path, localFile, contentType, options);
        if (mode_ == ServiceMode::Both && r.ok) {
            UploadOptions o = options;
            o.upsert = true;   // the copy follows Supabase, which already decided
            Note(new_->Upload(bucket, path, localFile, contentType, o));
        }
        return r;
    }
    Response ReadPublic(const std::string& bucket, const std::string& path, const std::string& query = {}) override {
        if (mode_ == ServiceMode::Aws) return new_->ReadPublic(bucket, path, query);
        if (mode_ == ServiceMode::Both) { Response a = new_->ReadPublic(bucket, path, query); if (a.ok) return a; }
        return old_->ReadPublic(bucket, path, query);
    }
    Response Read(const std::string& bucket, const std::string& path) override {
        if (mode_ == ServiceMode::Aws) return new_->Read(bucket, path);
        if (mode_ == ServiceMode::Both) { Response a = new_->Read(bucket, path); if (a.ok) return a; }
        return old_->Read(bucket, path);
    }
    Response List(const std::string& bucket, const ListOptions& options) override {
        return mode_ == ServiceMode::Aws ? new_->List(bucket, options) : old_->List(bucket, options);
    }
    Response Remove(const std::string& bucket, const std::vector<std::string>& paths) override {
        if (mode_ == ServiceMode::Aws) return new_->Remove(bucket, paths);
        Response r = old_->Remove(bucket, paths);
        if (mode_ == ServiceMode::Both && r.ok) Note(new_->Remove(bucket, paths));
        return r;
    }
    Response RemoveObject(const std::string& bucket, const std::string& path) override {
        if (mode_ == ServiceMode::Aws) return new_->RemoveObject(bucket, path);
        Response r = old_->RemoveObject(bucket, path);
        if (mode_ == ServiceMode::Both && r.ok) Note(new_->RemoveObject(bucket, path));
        return r;
    }
    std::string PublicUrl(const std::string& bucket, const std::string& path) const override {
        return mode_ == ServiceMode::Aws ? new_->PublicUrl(bucket, path) : old_->PublicUrl(bucket, path);
    }

private:
    void Note(const Response& r) {
        if (r.ok) { ++mirror_->copied; return; }
        ++mirror_->failed;
        mirror_->lastError = r.error.empty() ? "status " + std::to_string(r.status) : r.error;
    }

    std::shared_ptr<Storage> old_, new_;
    ServiceMode mode_;
    std::shared_ptr<MirrorReport> mirror_;
};

} // namespace okay::backend
