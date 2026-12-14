// Visual Script editor (VisualScriptApp.hpp): the loading bars. Each counts real items (editor/VisualScriptLoad.hpp): a large
// graph built node by node and then wired, a large graph's checks one node per step, the block library one block per step. The
// work runs Config::workBudgetMs per frame, so the canvas keeps drawing. Written for this project (rule 19a).
#include "VisualScriptAppImpl.hpp"

#include <algorithm>
#include <cstdio>

namespace vsapp {

bool VisualScriptApp::Impl::startLoad(const std::string& path) {
    std::unique_ptr<vsed::VsGraphLoadJob> j(new vsed::VsGraphLoadJob(path));
    if (j->Failed()) { note("Could not open " + path, 2); return false; }
    if (loadJob) loadJob->Cancel();
    loadJob = std::move(j);
    note("Loading " + FileName(path) + " (" + std::to_string(loadJob->NodeCount()) + " blocks)...");
    if (!inFrame) { loadJob->Finish(); return takeLoaded(); }   // the API asked: open it now
    return true;
}

bool VisualScriptApp::Impl::takeLoaded() {
    if (!loadJob || !loadJob->Done()) return false;
    const std::string path = loadJob->Path();
    vsed::VsEditState& t = vsed::VsAddTab();
    vsed::ResetEditState(t);
    t.g = std::move(loadJob->Graph());
    t.g.path = path;
    vsed::VsMarkClean(t);
    t.frameAll = true;
    vsed::VsSaveTabList();
    loadJob.reset();
    settings.NoteFile(path);
    saveSettings();
    note("Opened " + FileName(path) + " (" + std::to_string(t.g.nodes.size()) + " blocks)");
    return true;
}

// At most this many blocks built or checked a frame, so a large graph always shows its bar for a few frames on a fast PC.
constexpr std::size_t kBlocksPerFrame = 500;

void VisualScriptApp::Impl::pumpWork(double budgetMs) {
    if (loadJob) {
        if (!loadJob->Pump(budgetMs, kBlocksPerFrame)) {
            if (loadJob->Done()) takeLoaded();
            else loadJob.reset();   // cancelled
        }
    }
    if (checkJob) {
        if (!checkJob->Pump(budgetMs, kBlocksPerFrame) && checkJob->Done()) {
            vsed::VsEditState& s = st();
            const std::string key = vsed::VsCheckKey(s.g.toText());
            if (key == checkJobKey) {   // still the graph it checked: these are its problems
                s.issues = checkJob->Issues();
                s.exportIssues = checkJob->ExportIssues();
                s.checkedText = key;
            }
            checkJob.reset();
        }
    }
    if (!libJob && inFrame) buildPaletteAll();   // the library is built from the first frames on, before the list is first opened
    if (libJob && !libJob->Done() && libJob->Progress().cancelled == false) {
        libJob->Pump(budgetMs);
        if (libJob->Done()) palAllFor = (std::size_t)-1;   // the list is made again from the whole library
    }
}

std::vector<okay::work::WorkProgress> VisualScriptApp::Impl::work() const {
    std::vector<okay::work::WorkProgress> out;
    if (loadJob && !loadJob->Done() && !loadJob->Cancelled()) out.push_back(loadJob->Progress());
    if (checkJob && !checkJob->Done()) out.push_back(checkJob->Progress());
    if (libJob && !libJob->Done() && !libJob->Progress().cancelled &&
        std::chrono::steady_clock::now() - libStarted >= std::chrono::milliseconds(250))
        out.push_back(libJob->Progress());
    return out;
}

void VisualScriptApp::Impl::cancelWork(const std::string& title) {
    auto match = [&](const okay::work::WorkProgress& p) { return title.empty() || p.title == title; };
    if (loadJob && match(loadJob->Progress())) { loadJob->Cancel(); note("Stopped loading " + FileName(loadJob->Path())); loadJob.reset(); }
    if (checkJob && match(checkJob->Progress())) { checkJob->Cancel(); checkJob.reset(); st().checkedText = checkJobKey; note("Check stopped"); }
    if (libJob && !libJob->Done() && match(libJob->Progress())) { libJob->Cancel(); note("Block library stopped: Graph > Add Block builds it again"); }
}

void VisualScriptApp::Impl::drawWork(float X, float Y, float W, float H) {
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_work").c_str(), X, Y, W, H)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddRectFilled(UI::Vec2(X, Y), UI::Vec2(X + W, Y + H), kStrip);
        std::string cancel;
        float y = Y;
        const std::vector<okay::work::WorkProgress> list = work();
        for (std::size_t i = 0; i < list.size(); ++i) {
            const okay::work::WorkProgress& p = list[i];
            // UI round 23 (VS-25): the bar and the button are a frame tall and Cancel is as wide as its word, so at 150% neither is
            // cut; the row step is the work row's height (workRowH, which frame() gives each bar). Before: 20 px and 70 px at any scale.
            const float fh = UI::GetFrameHeight(), rowH = workRowH();
            const float labelW = std::min(px(240.0f), W * 0.3f), buttonW = UI::CalcTextWidth("Cancel") + px(24.0f);
            const float top = y + std::floor((rowH - fh) * 0.5f);
            dl->AddText(UI::Vec2(X + px(10.0f), top + (fh - UI::GetTextLineHeight()) * 0.5f), kText, Fit(p.title, labelW - px(10.0f)).c_str());
            UI::SetCursorScreenPos(UI::Vec2(X + labelW, top));
            UI::ProgressBar(p.Fraction(), UI::Vec2(std::max(px(40.0f), W - labelW - buttonW - px(24.0f)), fh), p.Text().c_str());
            UI::SetCursorScreenPos(UI::Vec2(X + W - buttonW - px(10.0f), top));
            if (UI::Button(("Cancel##vswork" + std::to_string(i)).c_str(), UI::Vec2(buttonW, fh))) cancel = p.title;
            y += rowH;
        }
        if (!cancel.empty()) cancelWork(cancel);
    }
    UI::End();
}

// ---- VisualScriptApp ----------------------------------------------------------------------------------------------------------

std::vector<okay::work::WorkProgress> VisualScriptApp::Work() const { return m->work(); }
void VisualScriptApp::CancelWork(const std::string& title) { m->cancelWork(title); }
bool VisualScriptApp::PumpWork(double budgetMs) {
    m->inFrame = true;   // the same slicing a frame does
    m->pumpWork(budgetMs);
    m->inFrame = false;
    return !m->work().empty();
}
void VisualScriptApp::FinishWork() {
    auto busy = [this] { return m->loadJob || m->checkJob || (m->libJob && !m->libJob->Done() && !m->libJob->Progress().cancelled); };
    for (int guard = 0; guard < 10000000 && busy(); ++guard) PumpWork(1000.0);
}
okay::work::WorkProgress VisualScriptApp::LibraryProgress() const {
    okay::work::WorkProgress p;
    if (m->libJob) p = m->libJob->Progress();
    else p.title = "Building block library";
    return p;
}
std::size_t VisualScriptApp::LibraryApiBlocks() const { return m->libJob ? m->libJob->ApiRows() : 0; }
void VisualScriptApp::RebuildLibrary() {
    m->libJob.reset();
    m->palAllFor = (std::size_t)-1;
    m->inFrame = true;   // started, not finished: the frames build it with its bar
    m->buildPaletteAll();
    m->inFrame = false;
}

} // namespace vsapp
