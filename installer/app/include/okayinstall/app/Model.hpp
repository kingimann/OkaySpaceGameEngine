#pragma once
// The installer window's pages as plain state (no drawing): what each page shows, what its buttons may do, and where
// they lead. The window (installer/app/ui/InstallerUI.cpp) draws it with OkayUI; tests drive it directly.
//
//   Recovery     at start, when an earlier change was interrupted: Finish it, or Undo it. When its journal is damaged
//                beyond reading, neither can help: "Set the damaged journal aside and check all files" (stage 7).
//   Welcome      simple mode: the product, the folder it goes to (for you only), Install, and an "Options" link.
//   Options      advanced mode: the folder (typed or browsed), for you or for everyone (administrator rights only then),
//                optional components with their sizes, shortcuts, the channel, the licence, and the command line that
//                does the same without the window.
//   Licence      the licence text; accepting it is needed to install.
//   Maintenance  when this product is already installed: each install with its version and folder; Modify, Repair,
//                Verify, Update (only when asked: never forced), Uninstall, or install this version side by side.
//   Modify       the components of the chosen install.
//   Uninstall    a confirmation that says what is kept (projects, settings, the person's own files).
//   Progress     the job running: a bar, what it is doing, Pause / Resume, Cancel (a cancel puts everything back).
//   Tools        "Development tools" (stage 5): the SDKs for the platforms the person makes games for (ToolsModel.hpp);
//                reached from a link on Welcome, Maintenance, Done and Error, and left with Back.
//   Done / Error the result, with the log's location; an error says plainly what happened and that nothing was changed
//                when that is true.
// Our own design.
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Detect.hpp"
#include "okayinstall/app/Args.hpp"
#include "okayinstall/app/Session.hpp"
#include "okayinstall/app/Source.hpp"

namespace okayinstall::app {

enum class Page { Recovery, Welcome, Options, Licence, Maintenance, Modify, Uninstall, Progress, Done, Error, Tools };
const char* PageName(Page p);

struct ComponentRow {
    std::string id, name, description;
    std::uint64_t bytes = 0;
    bool required = false;
    bool on = false;
};

class Model {
public:
    /// `source` may be null (no files); `installs` are the installs found (all products: the model keeps this product's).
    void Start(const Options& cli, const Source* source, const Platform& platform, const std::vector<Installation>& installs,
               bool elevated);

    Page page() const { return page_; }
    void Go(Page p);
    /// Back to the page before (Options -> Welcome, Licence -> where it came from, Modify/Uninstall -> Maintenance).
    void Back();

    // ---- what the pages show ----
    std::string Title() const;                       ///< "Install OkaySpace 2.905.0"
    std::string ProductLine() const;                 ///< "OkaySpace 2.905.0 (stable)"
    const Source* source() const { return source_; }
    /// The game's branding (stage 4), or null for the plain OkaySpace look.
    /// The maintenance copy has no files but keeps the game's branding beside it, so this also works without a source.
    const Branding* branding() const { return brandFrom_ && brandFrom_->brand.has ? &brandFrom_->brand.branding : nullptr; }
    const LoadedBranding* loadedBranding() const { return brandFrom_ && brandFrom_->brand.has ? &brandFrom_->brand : nullptr; }
    /// The Welcome page's lines under the product: the branding's description, then "By <publisher>" and the website.
    std::vector<std::string> BrandLines() const;
    std::string folder;                              ///< the folder field (UTF-8)
    Scope scope = Scope::PerUser;
    std::vector<ComponentRow> components;            ///< Options / Modify
    bool startMenu = true, desktop = false;
    Channel channel = Channel::Stable;
    bool lts = false;
    bool sideBySide = false;
    bool licenceAccepted = false;
    std::uint64_t SelectedBytes() const;
    std::string ChannelNote() const;                 ///< what the chosen channel means here ("" when nothing to say)
    std::string ScopeNote() const;                   ///< "Needs administrator rights ..." for everyone
    std::string FolderProblem() const;               ///< "" when the folder can be used (CheckTarget)
    bool NeedsElevation() const;                     ///< an install for everyone from a process without the rights
    std::string CommandLine() const;                 ///< the same job without the window
    const std::vector<Installation>& installs() const { return installs_; }   ///< this product's
    std::vector<const Installation*> Pending() const;
    int selected = 0;                                ///< Maintenance: the chosen install
    const Installation* Selected() const;
    bool CanModifyOrRepairSelected() const;          ///< this installer carries the chosen install's version
    bool CanUpdateSelected() const;                  ///< this installer carries another version (offered, never forced)

    // ---- buttons ----
    void UseDefaultFolder();                         ///< the default for the scope and side-by-side choice
    void SetScope(Scope s);
    void SetSideBySide(bool on);
    void ChooseFolder(const std::string& f) { folder = f; }
    /// Install (Welcome or Options): needs the licence (accepted, or Welcome's button which says it accepts) and a usable
    /// folder. False with `why`.
    bool RequestInstall(bool fromWelcome, std::string& why);
    void RequestModify();                            ///< Maintenance -> Modify page (components of the chosen install)
    bool ApplyModify(std::string& why);
    bool RequestRepair(std::string& why);
    bool RequestVerify(std::string& why);
    bool RequestUpdate(std::string& why);
    void RequestUninstall();                         ///< -> the confirmation page
    bool ConfirmUninstall(std::string& why);
    void RequestSideBySide();                        ///< Maintenance -> Options with a new side-by-side folder
    bool RequestRecover(RecoverChoice c, std::string& why);
    /// The install whose journal is damaged beyond reading (stage 7, follow-up 13): the chosen one when it is, else the first
    /// such install. Null when there is none. Finish and Undo cannot help it.
    const Installation* DamagedJournal() const;
    /// "Set the damaged journal aside and check all files" (Recovery and Maintenance pages): a Repair of DamagedJournal()
    /// that first renames its journal to .okayinstall/txn-<date>.damaged (kept, never deleted), then checks every file
    /// against the record and repairs what is wrong. False with `why` when there is no damaged journal.
    bool RequestSetAsideJournal(std::string& why);

    // ---- the job ----
    bool HasJob() const { return jobReady_; }
    /// The job a button asked for (the host runs it with a Session); cleared by TakeJob.
    JobRequest TakeJob();
    const JobRequest& job() const { return job_; }
    std::string JobTitle() const;                    ///< "Installing", "Repairing", ...
    void JobFinished(const JobResult& r);
    const JobResult& result() const { return result_; }
    /// After a job: the installs found again (Maintenance shows them).
    void SetInstalls(const std::vector<Installation>& all);

private:
    void Queue(const JobRequest& j);
    std::vector<std::string> ChosenOptional() const;

    Options cli_;
    const Source* source_ = nullptr;
    const Source* brandFrom_ = nullptr;   // the source object even when it has no files (its branding)
    const Platform* platform_ = nullptr;
    bool elevated_ = false;
    std::vector<Installation> installs_;
    Page page_ = Page::Welcome;
    std::vector<Page> history_;
    bool jobReady_ = false;
    JobRequest job_;
    JobResult result_;
};

}  // namespace okayinstall::app
