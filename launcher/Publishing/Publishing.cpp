// Publishing Manager: one Steam upload from start to its history line (Publishing.hpp). Our own code.
#include "Publishing.hpp"

#include <ctime>

namespace okaypub {

bool SteamUpload::Start(const fs::path& configDir, const Product& p, const UploadRequest& req, const steam::ToolLocation& tool,
                        AuditSink* audit, std::string& error) {
    if (job_.Running()) { error = "An upload is still running."; return false; }
    if (tool.path.empty()) { error = "SteamCMD was not found. Download it (from Valve) or set its path first."; return false; }
    const fs::path scriptDir = ProductScriptDir(configDir, p.id);
    steam::Scripts scripts;
    std::vector<std::string> errors;
    if (!steam::MakeScripts(p, req.options, scriptDir, scripts, errors)) { error = errors.front(); return false; }
    fs::path appFile;
    if (!steam::WriteScripts(scripts, scriptDir, appFile, error)) return false;
    steam::LoginInfo login = req.login;
    if (login.account.empty()) login.account = p.steam.buildAccount;
    if (login.account.empty()) { error = "Type the Steam build account's name first."; return false; }

    const std::time_t now = std::time(nullptr);
    char stamp[32] = {0};
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &now);
#else
    gmtime_r(&now, &tmv);
#endif
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    log_ = ProductLogDir(configDir, p.id) / (std::string("upload-") + stamp + ".log");

    steam::RunSpec spec;
    spec.argv = steam::UploadArgv(tool.path, login, appFile.string());
    spec.secrets = {login.password, login.guardCode};
    if (!login.passwordInArguments) spec.promptPassword = login.password;   // the default: typed into its prompt, not in argv
    spec.logFile = log_;
    record_ = BuildRecord();
    record_.store = "steam";
    record_.appId = p.steam.appId;
    record_.version = p.version;
    record_.description = req.options.description.empty() ? p.name + (p.version.empty() ? std::string() : " " + p.version) : req.options.description;
    record_.branchSetLive = req.options.setLiveBranch;
    record_.by = req.by;
    record_.at = (std::int64_t)now;
    record_.logFile = log_.string();
    audit_ = audit;
    finished_ = false;
    AuditEvent start{kActUploadStart, SteamTarget(p.steam.appId), {{"product", p.id}, {"branch", req.options.setLiveBranch},
                                                                         {"preview", req.options.preview ? "yes" : "no"}}, "ok", 0};
    if (!job_.Start(spec, error)) {
        start.outcome = "failed";
        if (audit_) audit_->Record(start);
        return false;
    }
    if (audit_) audit_->Record(start);
    started_ = true;
    if (req.options.preview) record_.result = "preview";
    return true;
}

bool SteamUpload::Poll() {
    if (!started_) return false;
    const bool still = job_.Poll();
    if (!still && !finished_) {
        finished_ = true;
        const steam::Progress& s = job_.State();
        record_.buildId = s.buildId;
        if (s.phase == steam::Phase::Succeeded) { if (record_.result != "preview") record_.result = "ok"; }
        else if (s.phase == steam::Phase::Cancelled) record_.result = "cancelled";
        else record_.result = "failed";
        if (record_.result != "ok") record_.branchSetLive.clear();
        const bool good = record_.result == "ok" || record_.result == "preview";
        AuditEvent done{good ? kActUploadDone : kActUploadFailed,
                        SteamTarget(record_.appId, record_.buildId),
                        {{"result", record_.result}, {"branch", record_.branchSetLive}, {"error", s.errorId}},
                        good ? "ok" : "failed", 0};
        if (audit_) audit_->Record(done);
    }
    return still;
}

bool SteamUpload::Finished(BuildRecord& out) const {
    if (!finished_) return false;
    out = record_;
    return true;
}

}  // namespace okaypub
