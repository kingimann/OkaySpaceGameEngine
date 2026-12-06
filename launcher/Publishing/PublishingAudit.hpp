#pragma once
// Publishing Manager: the audit hook and the permission check. The core calls an AuditSink for every admin action (connect,
// upload, go-live, rollback, settings and secret changes). Two sinks:
//   RpcAuditSink   the server's audit log: POST /rest/v1/rpc/log_publishing_action (docs/sql/admin.sql), sent through the
//                  admin's own signed-in session (AccountService::Api, the same path launcher/OfficialAdmin.hpp's OaLog uses);
//   FileAuditSink  an append-only local file (<config>/publishing/audit.log, one JSON object per line), also the fallback when
//                  the server cannot be reached or refuses.
// The server's rules are checked here first, so a bad call is caught in tests: the action matches ^[a-z][a-z0-9_]{0,47}$, the
// target is at most 200 characters, the detail is a flat JSON object of at most 4000 bytes whose keys never contain passw,
// secret, token, key, credential, authorization or cookie, and whose values do not look like a bearer, basic or JWT value.
// The action's first word picks the permission the server checks: upload*, golive*, secrets*, anything else view.
//
// The UI asks POST /rest/v1/rpc/publishing_can {"p_permission":"upload"} before it shows the upload, go-live and secret
// controls; the server enforces it anyway. Our own code; no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingModel.hpp"
#include "okay/Backend/Transport.hpp"   // okay::backend::Response (AccountService's ApiResponse)

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace okaypub {

// Action names (the server adds no prefix; the first word picks the permission).
inline constexpr const char* kActConnect = "connect";                ///< Web API key checked / apps listed
inline constexpr const char* kActConfigChange = "config_change";     ///< a product's settings saved
inline constexpr const char* kActDiagnostics = "diagnostics";
inline constexpr const char* kActToolInstall = "tool_install";       ///< SteamCMD downloaded from Valve
inline constexpr const char* kActUploadStart = "upload_start";
inline constexpr const char* kActUploadDone = "upload_done";
inline constexpr const char* kActUploadFailed = "upload_failed";
inline constexpr const char* kActGoLiveBeta = "golive_beta";
inline constexpr const char* kActGoLiveDefault = "golive_default";
inline constexpr const char* kActGoLiveRollback = "golive_rollback";
inline constexpr const char* kActSecretsSave = "secrets_save";
inline constexpr const char* kActSecretsForget = "secrets_forget";

enum class Permission { View, Upload, GoLive, Secrets };
const char* PermissionId(Permission p);   ///< "view", "upload", "golive", "secrets"
/// The permission the server checks for `action` (its first word).
Permission PermissionForAction(const std::string& action);

struct AuditEvent {
    std::string action;
    std::string target;                                       ///< "steam:1172560 build 12"
    std::vector<std::pair<std::string, std::string>> detail;  ///< flat; keys like branch, build, files, bytes, store
    std::string outcome = "ok";                               ///< "ok", "refused", "failed"
    std::int64_t at = 0;                                      ///< Unix seconds (0 = now)
};

/// "" when the event follows the server's rules; else what is wrong (in plain words).
std::string CheckEvent(const AuditEvent& e);
/// A detail key the server refuses (passw, secret, token, key, credential, authorization, cookie anywhere in it).
bool DetailKeyRefused(const std::string& key);
/// A value that looks like a credential (Bearer / Basic prefix, or three base64url parts like a JWT).
bool ValueLooksSecret(const std::string& value);
/// The RPC's JSON body: {"p_action":..,"p_target":..,"p_detail":{..},"p_outcome":..}. Long values are cut so the detail fits.
std::string RpcBody(const AuditEvent& e);
/// "steam:<appId>" plus " build <id>" when known.
std::string SteamTarget(std::uint32_t appId, std::uint64_t buildId = 0);

class AuditSink {
public:
    virtual ~AuditSink() = default;
    /// Record one action. False when it was not recorded (the reason is in LastError()).
    virtual bool Record(const AuditEvent& e) = 0;
    const std::string& LastError() const { return lastError_; }

protected:
    std::string lastError_;
};

class FileAuditSink final : public AuditSink {
public:
    explicit FileAuditSink(fs::path file) : file_(std::move(file)) {}
    bool Record(const AuditEvent& e) override;
    const fs::path& File() const { return file_; }

private:
    fs::path file_;
};
/// <config>/publishing/audit.log
fs::path AuditLogFile(const fs::path& configDir);

/// Sends an RPC body to a path ("/rest/v1/rpc/log_publishing_action") through the admin's session and returns the answer.
using RpcPoster = std::function<okay::backend::Response(const std::string& path, const std::string& jsonBody)>;
/// The poster for an AccountService (or anything with Api(path, method, body)): a.Api(path, "POST", body).
template <class Account>
RpcPoster AccountPoster(const Account& a) {
    return [&a](const std::string& path, const std::string& body) { return a.Api(path, "POST", body); };
}

/// The server's refusal in plain words (SQL 42501 = no permission, 22023 = a bad value, rate limit, sign-in expired, offline).
std::string RpcErrorText(const okay::backend::Response& r);

class RpcAuditSink final : public AuditSink {
public:
    /// `fallback` (may be null) gets every event the server did not take, so nothing is lost.
    RpcAuditSink(RpcPoster post, AuditSink* fallback) : post_(std::move(post)), fallback_(fallback) {}
    bool Record(const AuditEvent& e) override;

private:
    RpcPoster post_;
    AuditSink* fallback_;
};

/// Ask the server whether this admin has `p` (POST /rest/v1/rpc/publishing_can). False on any failure, with `why` set.
bool CanDo(const RpcPoster& post, Permission p, std::string* why = nullptr);

}  // namespace okaypub
