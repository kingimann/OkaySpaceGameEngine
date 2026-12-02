// The installer window's pages as plain state (Model.hpp). Our own design.
#include "okayinstall/app/Model.hpp"

#include <algorithm>

#include "okayinstall/SafePath.hpp"
#include "okayinstall/win/CommandLine.hpp"   // JoinCommandLine: the command line shown on the Options page (pure code)

namespace okayinstall::app {

const char* PageName(Page p) {
    switch (p) {
        case Page::Recovery: return "recovery";
        case Page::Welcome: return "welcome";
        case Page::Options: return "options";
        case Page::Licence: return "licence";
        case Page::Maintenance: return "maintenance";
        case Page::Modify: return "modify";
        case Page::Uninstall: return "uninstall";
        case Page::Progress: return "progress";
        case Page::Done: return "done";
        case Page::Error: return "error";
        case Page::Tools: return "tools";
    }
    return "";
}

void Model::Start(const Options& cli, const Source* source, const Platform& platform, const std::vector<Installation>& all,
                  bool elevated) {
    cli_ = cli;
    source_ = source && source->Has() ? source : nullptr;
    brandFrom_ = source;
    platform_ = &platform;
    elevated_ = elevated;
    scope = cli.scope;
    startMenu = cli.startMenu;
    desktop = cli.desktop || (source && source->Has() && source->brand.has && source->brand.branding.desktopShortcut);
    channel = source_ && !cli.channelGiven ? source_->manifest.channel : cli.channel;
    lts = cli.lts;
    sideBySide = cli.sideBySide;
    licenceAccepted = cli.acceptLicence;
    history_.clear();
    jobReady_ = false;
    result_ = JobResult();
    SetInstalls(all);
    components.clear();
    if (source_) {
        std::set<std::string> sel;
        std::string err;
        if (!ResolveSelection(source_->manifest, cli.components, !cli.componentsGiven, sel, err))
            ResolveSelection(source_->manifest, {}, true, sel, err);
        for (const Component& c : source_->manifest.components) {
            ComponentRow row;
            row.id = c.id;
            row.name = c.name.empty() ? c.id : c.name;
            row.description = c.description;
            row.required = c.required;
            row.on = sel.count(c.id) > 0;
            row.bytes = source_->manifest.BytesOf({c.id});
            components.push_back(std::move(row));
        }
    }
    if (!cli.dir.empty()) folder = cli.dir;
    else UseDefaultFolder();

    // The first page.
    auto findDir = [&]() -> int {
        if (cli.dir.empty()) return installs_.empty() ? -1 : 0;
        const fs::path want = fs::u8path(cli.dir).lexically_normal();
        for (std::size_t i = 0; i < installs_.size(); ++i)
            if (installs_[i].entry.root.lexically_normal() == want) return int(i);
        return -1;
    };
    if (!Pending().empty() || cli.action == Action::Recover) { page_ = Page::Recovery; return; }
    switch (cli.action) {
        case Action::Modify:
        case Action::Repair:
        case Action::Verify:
        case Action::Update:
        case Action::Uninstall: {
            const int i = findDir();
            if (i < 0) {
                result_.message = cli.dir.empty() ? "No install of this product was found on this computer."
                                                  : "Nothing installed by OkayInstaller was found in " + cli.dir + ".";
                result_.exitCode = kExitFolder;
                page_ = Page::Error;
                return;
            }
            selected = i;
            page_ = Page::Maintenance;
            if (cli.action == Action::Modify) RequestModify();
            if (cli.action == Action::Uninstall) RequestUninstall();
            return;
        }
        case Action::Install: page_ = source_ ? Page::Welcome : Page::Error; break;
        default: page_ = !installs_.empty() ? Page::Maintenance : source_ ? Page::Welcome : Page::Error; break;
    }
    if (page_ == Page::Error && result_.message.empty()) {
        result_.message = "This installer has no files to install from. Download the full installer, or start it with "
                          "--payload <file or folder> or --source-url <address>.";
        result_.exitCode = kExitSource;
    }
}

void Model::SetInstalls(const std::vector<Installation>& all) {
    installs_.clear();
    const std::string product = source_ ? source_->manifest.product : std::string();
    for (const Installation& in : all)
        if (product.empty() || in.entry.product == product) installs_.push_back(in);
    if (selected >= int(installs_.size())) selected = installs_.empty() ? 0 : int(installs_.size()) - 1;
}

void Model::Go(Page p) {
    if (p == page_) return;
    history_.push_back(page_);
    page_ = p;
}

void Model::Back() {
    if (history_.empty()) return;
    page_ = history_.back();
    history_.pop_back();
}

std::string Model::Title() const {
    const std::string name = source_ ? source_->manifest.displayName : installs_.empty() ? "OkaySpace" : installs_[0].entry.displayName;
    switch (page_) {
        case Page::Recovery: return "An earlier change was interrupted";
        case Page::Maintenance: return name + " is installed";
        case Page::Modify: return "Change the components";
        case Page::Uninstall: return "Remove " + name;
        case Page::Licence: return "Licence";
        case Page::Options: return "Install options";
        case Page::Progress: return JobTitle();
        case Page::Done: return "Done";
        case Page::Error: return "That did not work";
        case Page::Tools: return "Development tools";
        case Page::Welcome: break;
    }
    return source_ ? "Install " + name + " " + source_->manifest.version : "Install " + name;
}

std::vector<std::string> Model::BrandLines() const {
    std::vector<std::string> out;
    const Branding* b = branding();
    if (!b) return out;
    if (!b->description.empty()) out.push_back(b->description);
    if (!b->publisher.empty()) out.push_back("By " + b->publisher);
    if (!b->website.empty()) out.push_back(b->website);
    return out;
}

std::string Model::ProductLine() const {
    if (!source_) return "";
    const Manifest& m = source_->manifest;
    if (branding()) return m.displayName + " " + m.version;   // a game has no release channels to show
    return m.displayName + " " + m.version + " (" + ChannelName(m.channel) + ")";
}

std::uint64_t Model::SelectedBytes() const {
    std::uint64_t n = 0;
    for (const ComponentRow& c : components) if (c.on || c.required) n += c.bytes;
    return n;
}

std::string Model::ChannelNote() const {
    const ServerChannel sc = ServerChannelFor(channel, lts);
    std::string s;
    if (source_ && source_->kind != SourceKind::Online) {
        if (source_->manifest.channel != channel)
            s = std::string("This installer carries the ") + ChannelName(source_->manifest.channel) +
                " files; the channel only changes what an online install downloads.";
        return s;
    }
    s = "Online installs read the \"" + sc.name + "\" folder of the release server.";
    if (!sc.note.empty()) s += " " + sc.note;
    return s;
}

std::string Model::ScopeNote() const {
    if (scope == Scope::PerUser) return "Only you can use it. No administrator rights are needed.";
    return elevated_ ? "Everyone on this computer can use it."
                     : "Everyone on this computer can use it. Windows asks for administrator rights once, for this install only.";
}

std::string Model::FolderProblem() const {
    if (folder.empty()) return "Choose a folder.";
    if (!platform_) return "";
    const TargetVerdict v = CheckTarget(fs::u8path(folder), scope, *platform_);
    if (!v.ok) return v.reason.empty() ? "That folder cannot be used." : v.reason;
    if (v.needsElevation && scope == Scope::PerUser)
        return "You cannot write in that folder without administrator rights. Choose a folder of your own, or install for everyone.";
    for (const Installation& in : installs_)
        if (in.entry.root.lexically_normal() == v.folder.lexically_normal())
            return in.entry.displayName + " " + in.entry.version + " is already installed there. Choose another folder to install side by side.";
    return "";
}

bool Model::NeedsElevation() const { return scope == Scope::AllUsers && !elevated_; }

std::vector<std::string> Model::ChosenOptional() const {
    std::vector<std::string> v;
    for (const ComponentRow& c : components) if (c.on && !c.required) v.push_back(c.id);
    return v;
}

std::string Model::CommandLine() const {
    Options o;
    o.action = Action::Install;
    o.dir = folder;
    o.scope = scope;
    o.scopeGiven = scope != Scope::PerUser;
    o.componentsGiven = true;
    o.components = ChosenOptional();
    o.channelGiven = channel != Channel::Stable || lts;
    o.channel = channel;
    o.lts = lts;
    o.quiet = true;
    o.acceptLicence = true;
    o.startMenu = startMenu;
    o.desktop = desktop;
    o.sourceUrl = source_ && source_->kind == SourceKind::Online ? cli_.sourceUrl : std::string();
    o.payload = cli_.payload;
    return win::JoinCommandLine("OkayInstaller.exe", ToArgs(o));
}

std::vector<const Installation*> Model::Pending() const {
    std::vector<const Installation*> v;
    for (const Installation& in : installs_) if (in.state == InstallState::Pending) v.push_back(&in);
    return v;
}

const Installation* Model::Selected() const {
    return selected >= 0 && selected < int(installs_.size()) ? &installs_[selected] : nullptr;
}

bool Model::CanModifyOrRepairSelected() const {
    const Installation* in = Selected();
    return in && source_ && source_->manifest.product == in->entry.product && source_->manifest.version == in->entry.version;
}

bool Model::CanUpdateSelected() const {
    const Installation* in = Selected();
    return in && in->state == InstallState::Installed && source_ && source_->manifest.product == in->entry.product &&
           source_->manifest.version != in->entry.version;
}

void Model::UseDefaultFolder() {
    if (source_ && platform_) folder = PathText(DefaultRoot(*platform_, scope, source_->manifest, sideBySide));
}

void Model::SetScope(Scope s) {
    const bool wasDefault = source_ && platform_ && folder == PathText(DefaultRoot(*platform_, scope, source_->manifest, sideBySide));
    scope = s;
    if (wasDefault || folder.empty()) UseDefaultFolder();
}

void Model::SetSideBySide(bool on) {
    const bool wasDefault = source_ && platform_ && folder == PathText(DefaultRoot(*platform_, scope, source_->manifest, sideBySide));
    sideBySide = on;
    if (wasDefault || folder.empty()) UseDefaultFolder();
}

void Model::Queue(const JobRequest& j) {
    job_ = j;
    jobReady_ = true;
    result_ = JobResult();
    Go(Page::Progress);
}

JobRequest Model::TakeJob() {
    jobReady_ = false;
    return job_;
}

std::string Model::JobTitle() const {
    switch (job_.action) {
        case Action::Install: return "Installing";
        case Action::Modify: return "Changing the components";
        case Action::Repair: return job_.setAsideJournal ? "Setting the damaged journal aside and checking all files" : "Repairing";
        case Action::Verify: return "Checking the files";
        case Action::Update: return "Updating";
        case Action::Uninstall: return "Removing";
        case Action::Recover: return job_.recover == RecoverChoice::Finish ? "Finishing the interrupted change" : "Undoing the interrupted change";
        default: return "Working";
    }
}

bool Model::RequestInstall(bool fromWelcome, std::string& why) {
    if (!source_) { why = "This installer has no files to install from."; return false; }
    if (fromWelcome) licenceAccepted = true;   // the Welcome page says "By installing you accept the licence"
    if (!licenceAccepted) { why = "Please read and accept the licence first."; return false; }
    why = FolderProblem();
    if (!why.empty()) return false;
    JobRequest j;
    j.action = Action::Install;
    j.root = fs::u8path(folder);
    j.scope = scope;
    j.componentsGiven = true;
    j.components = ChosenOptional();
    j.startMenu = startMenu;
    j.desktop = desktop;
    j.sideBySide = sideBySide;
    Queue(j);
    return true;
}

void Model::RequestModify() {
    const Installation* in = Selected();
    if (!in) return;
    for (ComponentRow& c : components) c.on = c.required || in->record.selected.count(c.id) > 0;
    Go(Page::Modify);
}

bool Model::ApplyModify(std::string& why) {
    const Installation* in = Selected();
    if (!in) { why = "Choose an install first."; return false; }
    if (!CanModifyOrRepairSelected()) {
        why = "This installer carries " + (source_ ? source_->manifest.version : std::string("no files")) + "; use the installer of " +
              in->entry.version + " to change its components.";
        return false;
    }
    JobRequest j;
    j.action = Action::Modify;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    j.componentsGiven = true;
    j.components = ChosenOptional();
    Queue(j);
    return true;
}

bool Model::RequestRepair(std::string& why) {
    const Installation* in = Selected();
    if (!in) { why = "Choose an install first."; return false; }
    JobRequest j;
    j.action = Action::Repair;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    Queue(j);
    return true;
}

bool Model::RequestVerify(std::string& why) {
    const Installation* in = Selected();
    if (!in) { why = "Choose an install first."; return false; }
    JobRequest j;
    j.action = Action::Verify;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    Queue(j);
    return true;
}

bool Model::RequestUpdate(std::string& why) {
    if (!CanUpdateSelected()) { why = "This installer has no other version for that install."; return false; }
    const Installation* in = Selected();
    JobRequest j;
    j.action = Action::Update;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    Queue(j);
    return true;
}

void Model::RequestUninstall() {
    if (Selected()) Go(Page::Uninstall);
}

bool Model::ConfirmUninstall(std::string& why) {
    const Installation* in = Selected();
    if (!in) { why = "Choose an install first."; return false; }
    JobRequest j;
    j.action = Action::Uninstall;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    Queue(j);
    return true;
}

void Model::RequestSideBySide() {
    sideBySide = true;
    UseDefaultFolder();
    for (ComponentRow& c : components) c.on = c.required || (source_ && source_->manifest.FindComponent(c.id) &&
                                                             source_->manifest.FindComponent(c.id)->selectedByDefault);
    Go(Page::Options);
}

bool Model::RequestRecover(RecoverChoice c, std::string& why) {
    if (c == RecoverChoice::Ask) { why = "Choose Finish or Undo."; return false; }
    JobRequest j;
    j.action = Action::Recover;
    j.recover = c;
    Queue(j);
    return true;
}

const Installation* Model::DamagedJournal() const {
    const Installation* sel = Selected();
    if (sel && sel->journalDamaged) return sel;
    for (const Installation& in : installs_)
        if (in.journalDamaged) return &in;
    return nullptr;
}

bool Model::RequestSetAsideJournal(std::string& why) {
    const Installation* in = DamagedJournal();
    if (!in) { why = "No install has a damaged journal."; return false; }
    JobRequest j;
    j.action = Action::Repair;
    j.setAsideJournal = true;
    j.root = in->entry.root;
    j.scope = in->entry.scope;
    Queue(j);
    return true;
}

void Model::JobFinished(const JobResult& r) {
    result_ = r;
    history_.clear();   // after a job, Back does not return into it
    page_ = (r.ok() || r.exitCode == kExitDamaged) ? Page::Done : Page::Error;
}

}  // namespace okayinstall::app
