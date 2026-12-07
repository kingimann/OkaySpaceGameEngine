// Publishing Manager: the audit sinks and the permission check (PublishingAudit.hpp). Our own code; the rules mirror the
// server's log_publishing_action and publishing_can in docs/sql/admin.sql. JSON through okay/Core/Json.hpp.
#include "PublishingAudit.hpp"

#include "okay/Core/Json.hpp"

#include <cctype>
#include <ctime>
#include <fstream>
#include <system_error>

namespace okaypub {

namespace json = okay::json;

const char* PermissionId(Permission p) {
    switch (p) {
        case Permission::View: return "view";
        case Permission::Upload: return "upload";
        case Permission::GoLive: return "golive";
        case Permission::Secrets: return "secrets";
    }
    return "view";
}

Permission PermissionForAction(const std::string& action) {
    const std::string first = action.substr(0, action.find('_'));
    if (first == "upload") return Permission::Upload;
    if (first == "golive") return Permission::GoLive;
    if (first == "secrets") return Permission::Secrets;
    return Permission::View;
}

bool DetailKeyRefused(const std::string& key) {
    std::string k;
    for (char c : key) k.push_back((char)std::tolower((unsigned char)c));
    for (const char* bad : {"passw", "secret", "token", "key", "credential", "authorization", "cookie"})
        if (k.find(bad) != std::string::npos) return true;
    return false;
}

bool ValueLooksSecret(const std::string& value) {
    std::string low;
    for (char c : value) low.push_back((char)std::tolower((unsigned char)c));
    if (low.rfind("bearer ", 0) == 0 || low.rfind("basic ", 0) == 0) return true;
    // A JWT: three base64url parts joined by dots, the first starting "eyJ".
    if (value.rfind("eyJ", 0) == 0) {
        int dots = 0;
        bool ok = true;
        for (char c : value) {
            if (c == '.') ++dots;
            else if (!(std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '=')) ok = false;
        }
        if (ok && dots == 2) return true;
    }
    return false;
}

std::string CheckEvent(const AuditEvent& e) {
    const std::string& a = e.action;
    bool ok = !a.empty() && a.size() <= 48 && a[0] >= 'a' && a[0] <= 'z';
    for (char c : a) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) ok = false;
    if (!ok) return "The action name \"" + a + "\" is not allowed (lower-case letters, digits and _, at most 48).";
    if (a.rfind("publishing_", 0) == 0) return "The action name has no publishing_ prefix.";
    if (e.target.size() > 200) return "The target is longer than 200 characters.";
    if (e.outcome != "ok" && e.outcome != "refused" && e.outcome != "failed") return "The outcome must be ok, refused or failed.";
    for (const auto& kv : e.detail) {
        if (DetailKeyRefused(kv.first)) return "The detail name \"" + kv.first + "\" is refused by the server (it looks like a secret's name).";
        if (ValueLooksSecret(kv.second)) return "The detail \"" + kv.first + "\" looks like a credential and is never logged.";
    }
    return {};
}

std::string SteamTarget(std::uint32_t appId, std::uint64_t buildId) {
    return "steam:" + std::to_string(appId) + (buildId ? " build " + std::to_string(buildId) : std::string());
}

std::string RpcBody(const AuditEvent& e) {
    json::Value detail = json::Value::Obj();
    std::size_t budget = 3800;   // the server takes at most 4000 bytes of detail; keep a margin for the quoting
    for (const auto& kv : e.detail) {
        std::string v = kv.second;
        const std::size_t cost = kv.first.size() + 6;
        if (cost >= budget) break;
        if (v.size() > budget - cost) v = v.substr(0, budget - cost - 3) + "...";
        budget -= cost + v.size();
        detail.Set(kv.first, json::Value::Str(v));
    }
    json::Value o = json::Value::Obj();
    o.Set("p_action", json::Value::Str(e.action));
    o.Set("p_target", json::Value::Str(e.target.substr(0, 200)));
    o.Set("p_detail", detail);
    o.Set("p_outcome", json::Value::Str(e.outcome));
    return json::Write(o);
}

fs::path AuditLogFile(const fs::path& configDir) { return PublishingDir(configDir) / "audit.log"; }

bool FileAuditSink::Record(const AuditEvent& e) {
    const std::string bad = CheckEvent(e);
    if (!bad.empty()) { lastError_ = bad; return false; }
    json::Value o = json::Value::Obj();
    o.Set("at", json::Value::Num((double)(e.at ? e.at : (std::int64_t)std::time(nullptr))));
    o.Set("action", json::Value::Str(e.action));
    o.Set("target", json::Value::Str(e.target));
    json::Value d = json::Value::Obj();
    for (const auto& kv : e.detail) d.Set(kv.first, json::Value::Str(kv.second));
    o.Set("detail", d);
    o.Set("outcome", json::Value::Str(e.outcome));
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    std::ofstream f(file_, std::ios::binary | std::ios::app);   // append only: earlier lines are never rewritten
    f << json::Write(o) << "\n";
    f.close();
    if (!f) { lastError_ = "Could not write " + file_.string() + "."; return false; }
    return true;
}

std::string RpcErrorText(const okay::backend::Response& r) {
    if (!r.reached) return "The server could not be reached; the action was kept in the local audit log.";
    json::Value v;
    std::string code, message;
    if (json::Parse(r.body, v) && v.IsObject()) {
        if (const json::Value* c = v.Get("code"); c && c->IsString()) code = c->string;
        if (const json::Value* m = v.Get("message"); m && m->IsString()) message = m->string;
    }
    if (code == "42501") return "Your role does not allow this publishing action (ask the owner for the permission).";
    if (code == "22023") return "The server refused a value in the audit entry" + (message.empty() ? std::string(".") : ": " + message);
    if (r.status == 429 || message.find("rate") != std::string::npos) return "Too many publishing actions in a minute; wait a moment.";
    if (r.status == 401) return "Your sign-in has expired. Sign out and back in, then try again.";
    if (r.status == 404) return "The server does not have the publishing audit yet (run docs/sql/admin.sql on Supabase).";
    return "The server answered HTTP " + std::to_string(r.status) + ".";
}

bool RpcAuditSink::Record(const AuditEvent& e) {
    const std::string bad = CheckEvent(e);
    if (!bad.empty()) { lastError_ = bad; return false; }
    if (!post_) { lastError_ = "Not signed in."; return fallback_ ? fallback_->Record(e) : false; }
    const okay::backend::Response r = post_("/rest/v1/rpc/log_publishing_action", RpcBody(e));
    if (r.ok) { lastError_.clear(); return true; }
    lastError_ = RpcErrorText(r);
    if (fallback_) fallback_->Record(e);   // kept locally, but still reported as not on the server
    return false;
}

bool CanDo(const RpcPoster& post, Permission p, std::string* why) {
    if (!post) { if (why) *why = "Not signed in."; return false; }
    const okay::backend::Response r = post("/rest/v1/rpc/publishing_can", std::string("{\"p_permission\":\"") + PermissionId(p) + "\"}");
    if (!r.ok) { if (why) *why = RpcErrorText(r); return false; }
    json::Value v;
    if (!json::Parse(r.body, v) || !v.IsBool()) { if (why) *why = "The server's answer was not yes or no."; return false; }
    if (!v.boolean && why) *why = std::string("Your role does not have the ") + PermissionId(p) + " permission for publishing.";
    return v.boolean;
}

}  // namespace okaypub
