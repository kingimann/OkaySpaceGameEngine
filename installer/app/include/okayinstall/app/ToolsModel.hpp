#pragma once
// The "Development tools" page as plain state (stage 5; docs/engine/okayinstaller_app.md section 11): which platforms the
// person makes games for (saved in <user data>/OkayInstaller/dev_targets.json), the last check's report, the beginner view
// or the details, and what each row's buttons may do. The window (ui/InstallerUI.cpp) draws it and runs the check on a
// worker thread; tests drive it directly. Our own design.
//
// The page only looks. "Get it" and "Licence" open the vendor's own https page in the browser; nothing is downloaded,
// installed or recorded. The Microsoft GDK row says only "Detected" or "Not detected", with its official page (CLAUDE.md
// rule 24d).
#include <filesystem>
#include <string>

#include "okayinstall/sdk/Sdk.hpp"

namespace okayinstall::app {

class ToolsModel {
public:
    /// Read the saved choice (Windows when none was saved).
    void Start(const std::filesystem::path& userData);
    unsigned targets() const { return targets_; }
    bool Has(unsigned t) const { return (targets_ & t) != 0; }
    /// Tick or untick a platform; saves the choice and asks for a new check. False with `why` when it could not be saved
    /// (the choice still applies to this run).
    bool SetTarget(unsigned t, bool on, std::string& why);

    bool details = false;                    ///< the "Show details" box

    // ---- the check ----
    bool WantsCheck() const { return wantsCheck_; }
    unsigned TakeCheck();                    ///< the targets to check; clears WantsCheck
    void RequestCheck() { wantsCheck_ = true; }
    void SetReport(const sdk::Report& r);
    bool HasReport() const { return hasReport_; }
    const sdk::Report& report() const { return report_; }
    bool checking = false;                   ///< a check runs on the worker thread

    // ---- what a row shows ----
    /// "Found 10.0.22621.0", "Missing", "Too old (14.29)", "Detected 241000" (the GDK), "Managed by the Android tools".
    static std::string StateText(const sdk::Row& r);
    /// 0 fine (found / detected / an optional row that is not needed), 1 something to do, 2 another tool manages it.
    static int Tone(const sdk::Row& r);
    /// The page's button for a row's official page: "Get it", or "Official page" for the GDK; "" when there is none or
    /// nothing is to be done (a found SDK).
    static std::string GetLabel(const sdk::Row& r);
    /// One line per platform: "Windows: Ready." / "Web: 1 thing to do."
    static std::string TargetLine(const sdk::TargetResult& t);

private:
    std::filesystem::path userData_;
    unsigned targets_ = sdk::kDefaultTargets;
    bool wantsCheck_ = true;
    bool hasReport_ = false;
    sdk::Report report_;
};

}  // namespace okayinstall::app
