// OkayInstaller's window: the pages drawn with OkayUI (InstallerUI.hpp). Our own code on OkayUI's layout calls.
#include "InstallerUI.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "FileDialog.hpp"     // Browse...: the system's folder dialog, or our own built-in browser (shared/FileDialogUI.cpp)
#include "OkayThreads.hpp"    // okay::thr: the job's worker thread (rule 21a)
#include "OkayUIAppKit.hpp"   // okayuiapp: the design's colours, a filled bare window
#include "okay/UI/OkayUI.hpp"
#include "okayinstall/sdk/Host.hpp"   // OpenInBrowser ("Get it" opens the vendor's page; nothing is downloaded)

namespace okayinstall::app {

namespace UI = OkayUI;
using okayuiapp::kAccent;
using okayuiapp::kDim;
using okayuiapp::kError;
using okayuiapp::kLine;
using okayuiapp::kPanel;
using okayuiapp::kText;
using okayuiapp::kWarn;

namespace {

constexpr float kPad = 24.0f, kHeader = 70.0f, kFooter = 58.0f;

void Dim(const std::string& s) {
    UI::PushTextWrapPos(0.0f);
    UI::TextDisabled(s.c_str());
    UI::PopTextWrapPos();
}
void Wrapped(const std::string& s) { UI::TextWrapped(s.c_str()); }
void Colored(UI::Color32 c, const std::string& s) {
    UI::PushTextWrapPos(0.0f);
    UI::TextColored((unsigned char)(c & 0xff), (unsigned char)((c >> 8) & 0xff), (unsigned char)((c >> 16) & 0xff), s.c_str());
    UI::PopTextWrapPos();
}
void Heading(const std::string& s) {
    UI::Spacing(6.0f);
    UI::Text(s.c_str());
    UI::Spacing(2.0f);
}

std::string ScopeWords(Scope s) { return s == Scope::AllUsers ? "for everyone" : "for you"; }

std::string StateWords(InstallState s) {
    switch (s) {
        case InstallState::Installed: return "installed";
        case InstallState::Pending: return "interrupted";
        case InstallState::Missing: return "missing (the folder was removed)";
        case InstallState::Damaged: return "damaged";
    }
    return "";
}

// Options for the elevated copy that runs `j` (the same job, with no window).
Options OptionsForJob(const JobRequest& j, const Options& cli) {
    Options o;
    o.action = j.action;
    o.recover = j.recover;
    o.dir = PathText(j.root);
    o.scope = j.scope;
    o.scopeGiven = true;
    o.componentsGiven = j.componentsGiven && (j.action == Action::Install || j.action == Action::Modify);
    o.components = j.components;
    o.quiet = true;
    o.acceptLicence = true;
    o.startMenu = j.startMenu;
    o.desktop = j.desktop;
    o.sideBySide = j.sideBySide;
    o.setAsideJournal = j.setAsideJournal && j.action == Action::Repair;
    o.payload = cli.payload;
    o.sourceUrl = cli.sourceUrl;
    o.manifestSha256 = cli.manifestSha256;
    o.channel = cli.channel;
    o.channelGiven = cli.channelGiven;
    o.lts = cli.lts;
    return o;
}

}  // namespace

InstallerWindow::InstallerWindow(ProgramState& st) : st_(st) {
    const fs::path userData = st.platform->Paths().userData;
    tools_.Start(userData);
    toolsCheck_ = [userData](unsigned targets) { return CheckDevelopmentTools(userData, targets); };
    model_.Start(st.options, &st.source, *st.platform, DetectInstalls(st.env), st.elevated);   // (no files: only its branding is used)
    if (!st.sourceError.empty() && model_.page() == Page::Error) {
        JobResult r;
        r.exitCode = kExitSource;
        r.message = "The installer's files were refused: " + st.sourceError;
        model_.JobFinished(r);
    }
}

InstallerWindow::~InstallerWindow() {
    if (toolsThread_) {   // the check only reads; it ends by itself (vswhere has a 5 second limit)
        int status = 0;
        okay::thr::WaitThread(static_cast<okay::thr::Thread*>(toolsThread_), &status);
        toolsThread_ = nullptr;
    }
    if (thread_) {
        if (session_) session_->Cancel();
        int status = 0;
        okay::thr::WaitThread(static_cast<okay::thr::Thread*>(thread_), &status);
        thread_ = nullptr;
    }
}

std::string InstallerWindow::WindowTitle() const {
    if (const Branding* b = model_.branding()) return b->productName + " Setup - " + model_.Title();
    return "OkayInstaller - " + model_.Title();
}

bool InstallerWindow::JobRunning() const { return thread_ != nullptr; }

int InstallerWindow::JobThread(void* p) {
    InstallerWindow* w = static_cast<InstallerWindow*>(p);
    const JobRequest& j = w->running_;
    const bool needsRights = j.scope == Scope::AllUsers && !w->st_.elevated && j.action != Action::Verify;
    JobResult r;
    int code = -1;
    if (needsRights) code = RelaunchElevatedIfNeeded(w->st_, OptionsForJob(j, w->st_.options));
    if (code >= 0) {
        r.exitCode = code;
        r.outcome = code == kExitOk ? Outcome::Ok : Outcome::RolledBack;
        r.message = code == kExitOk ? "Done (by the installer with administrator rights)." : ExitCodeText(code);
        r.root = j.root;
        r.logFile = DefaultLogFolder(*w->st_.platform);
    } else {
        r = w->session_->Run(j);
    }
    w->jobResult_ = r;
    w->jobDone_.store(true);
    return 0;
}

void InstallerWindow::StartJob() {
    running_ = model_.TakeJob();
    if (!runJobs_) return;
    session_.reset(new Session(st_.env, st_.source.Has() ? &st_.source : nullptr));
    jobDone_.store(false);
    thread_ = okay::thr::CreateThread(&InstallerWindow::JobThread, "okayinstaller-job", this);
    if (!thread_) {   // no thread: run it here (the window waits)
        JobThread(this);
        model_.JobFinished(jobResult_);
        exitCode_ = jobResult_.exitCode;
        model_.SetInstalls(DetectInstalls(st_.env));
    }
}

void InstallerWindow::PollJob() {
    if (!thread_ || !jobDone_.load()) return;
    int status = 0;
    okay::thr::WaitThread(static_cast<okay::thr::Thread*>(thread_), &status);
    thread_ = nullptr;
    model_.SetInstalls(DetectInstalls(st_.env));
    model_.JobFinished(jobResult_);
    exitCode_ = jobResult_.exitCode;
}

int InstallerWindow::ToolsThread(void* p) {
    InstallerWindow* w = static_cast<InstallerWindow*>(p);
    w->toolsResult_ = w->toolsCheck_ ? w->toolsCheck_(w->toolsTargets_) : sdk::Report();
    w->toolsDone_.store(true);
    return 0;
}

void InstallerWindow::StartToolsCheck() {
    if (toolsThread_) return;   // one at a time: the new choice is checked when this one is collected
    toolsTargets_ = tools_.TakeCheck();
    tools_.checking = true;
    toolsDone_.store(false);
    if (runJobs_) toolsThread_ = okay::thr::CreateThread(&InstallerWindow::ToolsThread, "okayinstaller-tools", this);
    if (!toolsThread_) {   // tests (SetRunJobs(false)), or no thread: check here
        ToolsThread(this);
        tools_.SetReport(toolsResult_);
        tools_.checking = false;
    }
}

void InstallerWindow::PollToolsCheck() {
    if (!toolsThread_ || !toolsDone_.load()) return;
    int status = 0;
    okay::thr::WaitThread(static_cast<okay::thr::Thread*>(toolsThread_), &status);
    toolsThread_ = nullptr;
    tools_.SetReport(toolsResult_);
    tools_.checking = false;
}

void InstallerWindow::DrawTools() {
    Wrapped("Choose what you make games for. OkayInstaller checks the tools each one needs on this PC. It only looks: it never "
            "downloads, installs or copies them.");
    Heading("I make games for");
    const std::vector<unsigned>& all = sdk::AllTargetList();
    for (std::size_t i = 0; i < all.size(); ++i) {
        bool on = tools_.Has(all[i]);
        if (i) UI::SameLine(0.0f, 22.0f);
        if (UI::Checkbox(sdk::TargetTitle(all[i]), &on)) {
            std::string why;
            notice_ = tools_.SetTarget(all[i], on, why) ? "" : why;
        }
    }
    UI::Checkbox("Show details", &tools_.details);
    UI::Spacing(4.0f);
    if (!tools_.targets()) { Dim("Tick at least one platform."); return; }
    if (!tools_.HasReport()) { Dim("Checking this PC..."); return; }
    if (tools_.checking) Dim("Checking again...");
    const sdk::Report& rep = tools_.report();
    for (const sdk::TargetResult& t : rep.perTarget) {
        UI::Spacing(8.0f);
        Colored(t.ready ? kAccent : t.managed ? kDim : kWarn, ToolsModel::TargetLine(t));
        for (std::size_t i = 0; i < t.rows.size(); ++i) {
            const sdk::Row& r = t.rows[i];
            UI::PushID(int(t.target * 100 + i));
            UI::Indent(14.0f);
            const int tone = ToolsModel::Tone(r);
            const std::string line = r.name + (r.required ? "" : " (optional)") + ":  " + ToolsModel::StateText(r);
            Colored(tone == 1 ? kWarn : tone == 2 ? kDim : kText, line);
            UI::Indent(18.0f);
            if (!r.todo.empty() && r.id != "gdk") Dim(r.todo);
            else if (r.id == "gdk") Dim(r.best.note);
            const std::string get = ToolsModel::GetLabel(r);
            bool sameLine = false;
            if (!get.empty() && UI::SmallButton(get.c_str())) {
                std::string why;
                notice_ = sdk::OpenInBrowser(r.best.getUrl, why) ? "" : "Could not open the page (" + why + "): " + r.best.getUrl;
            }
            sameLine = !get.empty();
            if (r.id != "gdk" && r.best.state != sdk::State::Found && !r.best.licenceUrl.empty()) {
                if (sameLine) UI::SameLine();
                if (UI::SmallButton("Licence")) {
                    std::string why;
                    notice_ = sdk::OpenInBrowser(r.best.licenceUrl, why) ? "" : "Could not open the page (" + why + "): " + r.best.licenceUrl;
                }
            }
            if (tools_.details) {
                Dim("For: " + r.why);
                const std::string min = sdk::MinimumOf(r.id);
                if (r.id != "gdk") Dim("Oldest version accepted: " + (min.empty() ? std::string("any") : min));
                for (const sdk::Sdk& c : r.copies) {
                    const std::string word = r.id == "gdk" ? (c.state == sdk::State::Found ? "Detected" : "Not detected") : sdk::StateWords(c.state);
                    Dim("- " + word + (c.version.empty() ? "" : " " + c.version) + (c.path.empty() ? "" : "   " + c.path));
                    if (!c.note.empty() && r.copies.size() > 1) { UI::Indent(12.0f); Dim(c.note); UI::Unindent(12.0f); }
                }
                if (!r.best.getUrl.empty()) Dim("Official page: " + r.best.getUrl);
            }
            UI::Unindent(18.0f);
            UI::Unindent(14.0f);
            UI::PopID();
        }
    }
    UI::Spacing(10.0f);
    Dim("\"Get it\" opens the vendor's own page in your browser. You install from there, under the vendor's licence. "
        "Nothing is downloaded or recorded by OkayInstaller.");
}

void InstallerWindow::Frame(float X, float Y, float W, float H) {
    okayuiapp::FollowDesignColours();
    // The game's look (stage 4): its colours over the design's, its pictures made into textures once.
    const Branding* brand = model_.branding();
    if (brand && !picturesTried_ && makeTex_) {
        picturesTried_ = true;
        const LoadedBranding& lb = *model_.loadedBranding();
        std::string why;
        logo_ = LoadBrandPicture(lb.logoPng, makeTex_, &why);
        if (!lb.logoPng.empty() && !logo_.tex) std::fprintf(stderr, "[okayinstaller] the logo is not shown: %s\n", why.c_str());
        background_ = LoadBrandPicture(lb.backgroundPng, makeTex_, &why);
        if (!lb.backgroundPng.empty() && !background_.tex) std::fprintf(stderr, "[okayinstaller] the background is not shown: %s\n", why.c_str());
    }
    look_ = LookFor(brand);
    look_.logo = logo_;
    look_.background = background_;
    rects_ = BrandRects();
    if (brand && brand->hasAccent) {
        okayuiapp::kAccent = look_.accent;   // links, the folder line, the progress bar's fill
        unsigned char* a = UI::Style().accent;
        a[0] = (unsigned char)((brand->accent >> 16) & 0xff);
        a[1] = (unsigned char)((brand->accent >> 8) & 0xff);
        a[2] = (unsigned char)(brand->accent & 0xff);
        a[3] = 255;
    }
    if (model_.HasJob()) StartJob();
    PollJob();
    PollToolsCheck();
    if (model_.page() == Page::Tools && tools_.WantsCheck()) StartToolsCheck();
    std::string why;

    if (okayuiapp::BeginFilled("##okayinstaller", X, Y, W, H, okayuiapp::kBack)) {
        const auto& dl = UI::GetWindowDrawList();
        // The header: the page's title over the design's raised surface (or the game's header colour and logo), an accent
        // line under it (BrandLook.cpp; the editor's preview draws the same).
        const std::string sub = model_.page() == Page::Welcome || model_.page() == Page::Options ? model_.ProductLine()
                                : brand ? brand->productName : "OkayInstaller";
        if (model_.page() == Page::Welcome)   // the game's background picture behind the Welcome page, under a veil
            DrawBrandBackground(dl, X, Y + kHeader, W, H - kHeader - kFooter, look_, (okayuiapp::kBack & 0x00ffffffu) | (150u << 24), &rects_);
        DrawBrandHeader(dl, X, Y, W, model_.Title(), sub, look_, &rects_);
        dl->AddLine(UI::Vec2(X, Y + H - kFooter), UI::Vec2(X + W, Y + H - kFooter), kLine);

        // The body: a scrolling region between the header and the footer.
        UI::SetCursorScreenPos(UI::Vec2(X + kPad, Y + kHeader + 14));
        UI::BeginChild("##body", W - 2 * kPad, H - kHeader - kFooter - 22, false);
        const Page page = model_.page();
        switch (page) {
            case Page::Welcome: {
                Wrapped(model_.source() ? model_.ProductLine() : "");
                for (const std::string& l : model_.BrandLines()) Dim(l);   // a game's description, publisher and website
                UI::Spacing(8.0f);
                UI::Text("It will be installed for you only, in:");
                Colored(kAccent, model_.folder);
                UI::Spacing(4.0f);
                Dim("Space needed: " + SizeText(model_.SelectedBytes()) + ". No administrator rights are needed.");
                const std::string prob = model_.FolderProblem();
                if (!prob.empty()) Colored(kError, prob);
                if (model_.source() && !model_.source()->note.empty()) Dim(model_.source()->note);
                UI::Spacing(14.0f);
                Wrapped("By clicking Install you accept the licence.");
                if (UI::TextLink("Read the licence")) model_.Go(Page::Licence);
                UI::Spacing(10.0f);
                if (UI::TextLink(brand ? "Options: folder, for everyone, components, shortcuts"
                                       : "Options: folder, for everyone, components, shortcuts, channel")) model_.Go(Page::Options);
                if (!brand) {   // a game's own installer (stage 4) is for players: no development tools there
                    UI::Spacing(6.0f);
                    if (UI::TextLink("Development tools: check the SDKs for the platforms you make games for")) model_.Go(Page::Tools);
                }
                break;
            }
            case Page::Options: {
                Heading("Folder");
                if (folderShown_ != model_.folder) {
                    std::snprintf(folderBuf_, sizeof folderBuf_, "%s", model_.folder.c_str());
                    folderShown_ = model_.folder;
                }
                UI::SetNextItemWidth(std::max(200.0f, UI::GetContentRegionAvail().x - 190.0f));
                if (UI::InputText("##folder", folderBuf_, int(sizeof folderBuf_))) { model_.ChooseFolder(folderBuf_); folderShown_ = model_.folder; }
                UI::SameLine();
                if (UI::Button("Browse...")) {
                    Model* m = &model_;
                    okay::filedialog::FolderOne("Choose the install folder", model_.folder, [m](const std::string& p) { m->ChooseFolder(p); });
                }
                UI::SameLine();
                if (UI::Button("Default")) model_.UseDefaultFolder();
                const std::string prob = model_.FolderProblem();
                if (!prob.empty()) Colored(kError, prob);

                Heading("Install for");
                int sc = model_.scope == Scope::AllUsers ? 1 : 0;
                if (UI::RadioButton("Just me", &sc, 0)) model_.SetScope(Scope::PerUser);
                UI::SameLine(0.0f, 24.0f);
                if (UI::RadioButton("Everyone on this computer", &sc, 1)) model_.SetScope(Scope::AllUsers);
                Dim(model_.ScopeNote());
                bool sbs = model_.sideBySide;
                if (UI::Checkbox("Keep each version in its own folder (side by side)", &sbs)) model_.SetSideBySide(sbs);

                Heading("Components");
                for (ComponentRow& c : model_.components) {
                    UI::PushID(c.id.c_str());
                    UI::BeginDisabled(c.required);
                    bool on = c.on || c.required;
                    const std::string label = c.name + "  (" + SizeText(c.bytes) + (c.required ? ", always installed" : "") + ")";
                    if (UI::Checkbox(label.c_str(), &on)) c.on = on;
                    UI::EndDisabled();
                    if (!c.description.empty()) { UI::Indent(28.0f); Dim(c.description); UI::Unindent(28.0f); }
                    UI::PopID();
                }
                Dim("Space needed: " + SizeText(model_.SelectedBytes()));

                Heading("Shortcuts");
                UI::Checkbox("Start menu", &model_.startMenu);
                UI::SameLine(0.0f, 24.0f);
                UI::Checkbox("Desktop", &model_.desktop);

                if (!brand) {   // a game has one channel: the section is OkaySpace's own
                Heading("Channel");
                int ch = model_.channel == Channel::Beta ? 2 : model_.channel == Channel::Experimental ? 3 : model_.lts ? 1 : 0;
                const int before = ch;
                UI::RadioButton("Stable", &ch, 0);
                UI::SameLine(0.0f, 18.0f);
                UI::RadioButton("Stable, LTS line", &ch, 1);
                UI::SameLine(0.0f, 18.0f);
                UI::RadioButton("Beta", &ch, 2);
                UI::SameLine(0.0f, 18.0f);
                UI::RadioButton("Experimental", &ch, 3);
                if (ch != before) {
                    model_.channel = ch == 2 ? Channel::Beta : ch == 3 ? Channel::Experimental : Channel::Stable;
                    model_.lts = ch == 1;
                }
                const std::string note = model_.ChannelNote();
                if (!note.empty()) Dim(note);
                }

                Heading("Licence");
                UI::Checkbox("I accept the licence", &model_.licenceAccepted);
                UI::SameLine(0.0f, 16.0f);
                if (UI::TextLink("Read it")) model_.Go(Page::Licence);

                Heading("The same without the window");
                Dim(model_.CommandLine());
                break;
            }
            case Page::Licence: {
                const std::string text = model_.source() && !model_.source()->licence.empty() ? model_.source()->licence : DefaultLicenceText();
                UI::BeginChild("##licence", 0.0f, std::max(120.0f, UI::GetContentRegionAvail().y - 40.0f), true);
                Wrapped(text);
                UI::EndChild();
                UI::Checkbox("I accept the licence", &model_.licenceAccepted);
                break;
            }
            case Page::Maintenance: {
                Wrapped("Choose an install, then what to do with it. Nothing is updated unless you ask.");
                UI::Spacing(6.0f);
                const auto& ins = model_.installs();
                for (std::size_t i = 0; i < ins.size(); ++i) {
                    const Installation& in = ins[i];
                    const std::string row = in.entry.displayName + " " + in.entry.version + "   " + ScopeWords(in.entry.scope) + ", " +
                                            StateWords(in.state) + "   " + PathText(in.entry.root);
                    UI::PushID(int(i));
                    if (UI::Selectable(row.c_str(), model_.selected == int(i))) model_.selected = int(i);
                    UI::PopID();
                }
                UI::Spacing(10.0f);
                if (model_.source()) Dim("This installer carries " + model_.ProductLine() + ".");
                else Dim("This installer carries no files: Verify, Uninstall and Repair checks work; changes need the installer of that version.");
                UI::Spacing(8.0f);
                const bool same = model_.CanModifyOrRepairSelected();
                UI::BeginDisabled(!same);
                if (UI::Button("Modify")) model_.RequestModify();
                UI::EndDisabled();
                UI::SameLine();
                Dim("Add or remove optional components.");
                const Installation* sel = model_.Selected();
                if (sel && sel->journalDamaged) {
                    Colored(kWarn, "Its journal is damaged and cannot be read: " + PathText(sel->journalFile));
                    if (UI::Button("Set the damaged journal aside and check all files")) model_.RequestSetAsideJournal(why);
                    UI::SameLine();
                    Dim("The journal is kept, renamed; then every file is checked and the wrong ones put back.");
                } else if (sel && sel->fullCheckOwed) {
                    Colored(kWarn, "A damaged journal was set aside; Repair checks every file and puts back what is wrong.");
                }
                if (UI::Button("Repair")) model_.RequestRepair(why);
                UI::SameLine();
                Dim("Put back every file that is missing or changed. Your own files are not touched.");
                if (UI::Button("Verify files")) model_.RequestVerify(why);
                UI::SameLine();
                Dim("Only check the files; nothing is changed.");
                if (model_.CanUpdateSelected()) {
                    const std::string label = "Update to " + model_.source()->manifest.version;
                    if (UI::Button(label.c_str())) model_.RequestUpdate(why);
                    UI::SameLine();
                    Dim("Only if you want it: the other versions stay as they are.");
                }
                if (UI::Button("Uninstall")) model_.RequestUninstall();
                UI::SameLine();
                Dim("Remove this install. Projects, settings and your own files are kept.");
                if (model_.source()) {
                    const std::string label = "Install " + model_.source()->manifest.version + " side by side";
                    if (UI::Button(label.c_str())) model_.RequestSideBySide();
                    UI::SameLine();
                    Dim("Another version in its own folder; the installed ones stay.");
                }
                if (!brand) {   // not in a game's own installer (stage 4)
                    UI::Spacing(12.0f);
                    if (UI::TextLink("Development tools: check the SDKs for the platforms you make games for")) model_.Go(Page::Tools);
                }
                break;
            }
            case Page::Modify: {
                const Installation* in = model_.Selected();
                if (in) Wrapped(in->entry.displayName + " " + in->entry.version + " in " + PathText(in->entry.root));
                UI::Spacing(6.0f);
                for (ComponentRow& c : model_.components) {
                    UI::PushID(c.id.c_str());
                    UI::BeginDisabled(c.required);
                    bool on = c.on || c.required;
                    const std::string label = c.name + "  (" + SizeText(c.bytes) + (c.required ? ", always installed" : "") + ")";
                    if (UI::Checkbox(label.c_str(), &on)) c.on = on;
                    UI::EndDisabled();
                    UI::PopID();
                }
                Dim("Unticking a component removes only its files; your own files stay.");
                break;
            }
            case Page::Uninstall: {
                const Installation* in = model_.Selected();
                if (in) Wrapped("Remove " + in->entry.displayName + " " + in->entry.version + " from " + PathText(in->entry.root) + "?");
                UI::Spacing(8.0f);
                Wrapped("Only the files this install put there are removed. Your projects, settings, saves and any other files you made are kept, "
                        "and the folder stays if anything is left in it.");
                break;
            }
            case Page::Recovery: {
                Wrapped("The installer was stopped in the middle of a change (a crash, a power cut, or it was closed). Nothing is half-done: "
                        "the change can be finished, or undone so everything is as it was before.");
                UI::Spacing(8.0f);
                for (const Installation* in : model_.Pending())
                    Colored(kWarn, in->entry.displayName + " " + in->entry.version + "   " + PathText(in->entry.root));
                UI::Spacing(8.0f);
                if (const Installation* d = model_.DamagedJournal()) {
                    // Stage 7, follow-up 13: the journal itself cannot be read, so the change can be neither finished nor undone.
                    Colored(kWarn, "The record of that change (its journal) is damaged and cannot be read: " + PathText(d->journalFile));
                    Wrapped("Finish and Undo cannot help, and nothing is ever guessed from a damaged journal. \"Set the damaged journal "
                            "aside and check all files\" renames it (it is kept, as .okayinstall/txn-<date>.damaged), then checks every "
                            "file against the install's record and puts back the ones that are missing or changed. Your own files are "
                            "not touched.");
                } else {
                    Dim("Undo is always possible. Finish needs the files the change had already fetched.");
                }
                break;
            }
            case Page::Progress: {
                const ProgressSnapshot p = frozen_ ? *frozen_ : session_ ? session_->Progress() : ProgressSnapshot();
                Wrapped(model_.JobTitle() + (model_.job().root.empty() ? "" : " in " + PathText(model_.job().root)));
                UI::Spacing(10.0f);
                char pct[32];
                std::snprintf(pct, sizeof pct, "%d %%", int(p.Fraction() * 100.0f + 0.5f));
                UI::ProgressBar(p.Fraction(), UI::Vec2(UI::GetContentRegionAvail().x, 22.0f), pct);
                UI::Spacing(6.0f);
                std::string what = p.paused ? "Paused. Nothing is half-done; Resume continues where it stopped." : p.cancelling ? "Cancelling: putting everything back..." : PhaseText(p.phase);
                Wrapped(what);
                if (p.bytesTotal) Dim(SizeText(p.bytesDone) + " of " + SizeText(p.bytesTotal));
                if (!p.current.empty() && !p.paused) Dim(p.current);
                break;
            }
            case Page::Done:
            case Page::Error: {
                const JobResult& r = model_.result();
                Colored(page == Page::Error ? kError : kText, r.message);
                for (std::size_t i = 0; i < r.bad.size() && i < 30; ++i) Dim("  " + r.bad[i]);
                if (!r.kept.empty()) Dim(std::to_string(r.kept.size()) + " files you made were kept in " + PathText(r.root) + ".");
                if (!r.logFile.empty()) {
                    UI::Spacing(8.0f);
                    Dim("The log: " + PathText(r.logFile));
                }
                if (!brand) {   // not in a game's own installer (stage 4)
                    UI::Spacing(12.0f);
                    if (UI::TextLink("Development tools: check the SDKs for the platforms you make games for")) model_.Go(Page::Tools);
                }
                break;
            }
            case Page::Tools: DrawTools(); break;
        }
        if (!notice_.empty()) { UI::Spacing(8.0f); Colored(kError, notice_); }
        UI::EndChild();

        // The footer: the page's buttons, on the right.
        const float by = Y + H - kFooter + 12;
        float bx = X + W - kPad;
        auto button = [&](const char* label, bool enabled = true) {
            const float bw = std::max(96.0f, UI::CalcTextWidth(label) + 32.0f);
            bx -= bw;
            UI::SetCursorScreenPos(UI::Vec2(bx, by));
            UI::BeginDisabled(!enabled);
            const bool hit = UI::Button(label, UI::Vec2(bw, 34.0f));
            UI::EndDisabled();
            bx -= 10.0f;
            return hit;
        };
        switch (page) {
            case Page::Welcome:
                if (button("Install", model_.source() != nullptr)) notice_ = model_.RequestInstall(true, why) ? "" : why;
                if (button("Close")) quit_ = true;
                break;
            case Page::Options:
                if (button("Install", model_.source() != nullptr)) notice_ = model_.RequestInstall(false, why) ? "" : why;
                if (button("Back")) { notice_.clear(); model_.Back(); }
                break;
            case Page::Licence:
                if (button("Back")) model_.Back();
                break;
            case Page::Maintenance:
                if (button("Close")) quit_ = true;
                break;
            case Page::Modify:
                if (button("Apply")) notice_ = model_.ApplyModify(why) ? "" : why;
                if (button("Back")) { notice_.clear(); model_.Back(); }
                break;
            case Page::Uninstall:
                if (button("Uninstall")) notice_ = model_.ConfirmUninstall(why) ? "" : why;
                if (button("Back")) model_.Back();
                break;
            case Page::Recovery:
                if (model_.DamagedJournal()) {
                    if (button("Set the damaged journal aside and check all files")) notice_ = model_.RequestSetAsideJournal(why) ? "" : why;
                    if (!model_.installs().empty() && button("Back to the installs")) { model_.selected = 0; model_.Go(Page::Maintenance); }
                    break;
                }
                if (button("Finish it")) notice_ = model_.RequestRecover(RecoverChoice::Finish, why) ? "" : why;
                if (button("Undo it")) notice_ = model_.RequestRecover(RecoverChoice::Undo, why) ? "" : why;
                break;
            case Page::Progress: {
                const bool paused = frozen_ ? frozen_->paused : session_ && session_->Paused();
                const bool running = thread_ != nullptr || frozen_ != nullptr;
                if (button("Cancel", running) && session_) session_->Cancel();
                if (button(paused ? "Resume" : "Pause", running) && session_) { if (paused) session_->Resume(); else session_->Pause(); }
                break;
            }
            case Page::Done:
                if (button("Close")) quit_ = true;
                if (!model_.installs().empty() && button("Back to the installs")) { model_.selected = 0; model_.Go(Page::Maintenance); }
                break;
            case Page::Tools:
                if (button("Back")) { notice_.clear(); model_.Back(); }
                if (button("Check again", !toolsThread_)) tools_.RequestCheck();
                break;
            case Page::Error:
                if (button("Close")) quit_ = true;
                if ((model_.source() || !model_.installs().empty()) && button("Back")) {
                    model_.Go(!model_.installs().empty() ? Page::Maintenance : Page::Welcome);
                }
                break;
        }
    }
    UI::End();
    okay::filedialog::DrawBuiltin();   // our own folder browser, when the system has no dialog (Linux without zenity / kdialog)
}

}  // namespace okayinstall::app
