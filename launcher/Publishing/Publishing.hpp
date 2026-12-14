#pragma once
// Publishing Manager: the entry file. The launcher's admin section includes this one header. See
// docs/release/publishing_manager.md for the design, what is done here versus on each store's website, and which facts are
// unverified.
//
//   PublishingModel.hpp    products, per-store settings, build history; products.json
//   Storefronts.hpp        the storefront adapters (Steam built; the others registered as not built yet)
//   SteamPipe.hpp          SteamPipe build scripts, the steamcmd command line, reading its output
//   SteamCmd.hpp           finding / downloading / checking SteamCMD, upload jobs, diagnostics
//   SteamWebApi.hpp        the Steamworks Web API, go-live and rollback confirmations
//   StorePage.hpp          store page and artwork checks, the preview layout
//   PublishingWizard.hpp   the guided steps
//   SteamFeatures.hpp      the Steam features catalogue and its helpers
//   PublishingSecrets.hpp  the publisher key and build password in the OS-protected store
//   PublishingAudit.hpp    the audit sinks and the permission check
//   PublishingExport.hpp   the editor's headless export as a depot's content
//
// SteamUpload below is one upload from start to the build history line, so the UI does not repeat those steps.
// Our own code; no <mutex>/<thread> (CLAUDE.md rule 21a).
#include "PublishingAudit.hpp"
#include "PublishingExport.hpp"
#include "PublishingModel.hpp"
#include "PublishingSecrets.hpp"
#include "PublishingWizard.hpp"
#include "SteamCmd.hpp"
#include "SteamFeatures.hpp"
#include "SteamPipe.hpp"
#include "SteamWebApi.hpp"
#include "StorePage.hpp"
#include "Storefronts.hpp"

#include <memory>
#include <string>

namespace okaypub {

struct UploadRequest {
    steam::ScriptOptions options;    ///< description, beta branch to set live, Preview
    steam::LoginInfo login;          ///< account (from the product), password ("" = steamcmd's saved sign-in), guard code
    std::string by;                  ///< the admin's account name, for the history
};

/// One Steam upload: writes the scripts into <config>/publishing/scripts/<product>, runs steamcmd with the log in
/// <config>/publishing/logs/<product>/upload-<time>.log, records upload_start and upload_done / upload_failed in the audit
/// sink, and gives the build history line when it ends. Poll it once a frame. Not copyable.
class SteamUpload {
public:
    /// False with plain `error` when the product cannot be uploaded (its scripts, no steamcmd) or steamcmd did not start.
    bool Start(const fs::path& configDir, const Product& p, const UploadRequest& req, const steam::ToolLocation& tool,
               AuditSink* audit, std::string& error);
    /// True while it runs.
    bool Poll();
    void Cancel() { job_.Cancel(); }
    bool SupplyGuardCode(const std::string& code) { return job_.SupplyGuardCode(code); }
    bool Running() const { return job_.Running(); }
    const steam::Progress& State() const { return job_.State(); }
    std::vector<std::string> TakeLines() { return job_.TakeLines(); }
    const fs::path& LogFile() const { return log_; }
    /// Once it ended: the history line (add it to the product's history and save the catalog). False before.
    bool Finished(BuildRecord& out) const;

private:
    steam::Job job_;
    BuildRecord record_;
    fs::path log_;
    AuditSink* audit_ = nullptr;
    bool started_ = false, finished_ = false;
};

}  // namespace okaypub
