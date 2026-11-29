// The editor's side of script live sync (ScriptLiveSyncHost.hpp). The decisions are shared/ScriptLiveSync.hpp (tested by
// tests/test_script_live_sync.cpp), loading again is shared/ScriptLiveApply.hpp; this file connects them to the editor: the scene, the
// Visual Script window's open graphs, the Script Editor's tabs, the Console and one ImGui question. Written for this project.
#include "ScriptLiveSyncHost.hpp"
#include "ScriptLiveApply.hpp"          // shared/
#include "ScriptEditorAppHost.hpp"      // ScriptEditorUnsavedTexts
#include "ScriptIde.hpp"                // LineDiff (the Compare view)
#include "VisualScriptModel.hpp"        // the open graphs (Session())
#include "ConsolePanel.hpp"             // ConsoleLog
#include "imgui.h"
#include "okay/Scene/SceneSerializer.hpp"
#include "../shared/ProjectCreate.hpp"  // okayproj::WriteTextAtomic

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace oked {
namespace ls = okay::livesync;
namespace vsed = okay::editor::vsed;

namespace {

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Question {
    std::string path;
    ls::FileKind kind = ls::FileKind::Graph;
    bool compare = false;
};

struct State {
    ls::Watcher watcher;
    ls::Waiting waiting;                 // changes that apply when Play ends
    std::vector<Question> questions;     // the file was changed by the program and the Visual Script window has unsaved changes to it
    std::string project;
    double nextList = 0.0;
    bool wasPlaying = false;
    okay::editor::EditorState* ed = nullptr;
};
State& S() { static State s; return s; }

vsed::VsEditState* FindTab(const std::string& path) {
    for (auto& t : vsed::Session().tabs)
        if (t && ls::SamePath(t->g.path, path)) return t.get();
    return nullptr;
}

bool ScriptTabHasUnsaved(const std::string& path) {
    for (const auto& kv : ScriptEditorUnsavedTexts())
        if (ls::SamePath(kv.first, path)) return true;
    return false;
}

/// The Visual Script window's tab shows the file again, from disk (one undo step: Ctrl+Z brings the tab's own text back).
void ReloadTab(vsed::VsEditState& st) {
    const std::string path = st.g.path;
    if (!st.g.load(path)) return;
    st.sel.clear();
    st.selected = -1;
    vsed::VsMarkClean(st);
    st.checkedText.clear();
    st.publishedText = st.g.toText();
}

/// Load the changed file again where it is used and say what happened (nothing at all when it was the editor's own save).
void Apply(okay::editor::EditorState& ed, const std::string& path, ls::FileKind kind) {
    bool tabShown = false;
    if (kind == ls::FileKind::Graph)
        if (vsed::VsEditState* t = FindTab(path)) {
            std::string theirs;
            if (ls::ReadAll(path, theirs) && ls::WithoutCr(theirs) != ls::WithoutCr(t->cleanText) && !t->g.dirty) { ReloadTab(*t); tabShown = true; }
        }
    const ls::ApplyResult r = kind == ls::FileKind::Graph ? ls::ReloadGraphFile(ed.scene(), path) : ls::ReloadScriptFile(ed.scene(), path);
    if (!r.ok) { ConsoleLog(ls::AppliedMessage(path, r.objects, r.error), 2); return; }
    if (r.objects - r.unchanged > 0) okay::SceneSerializer::ClearPrefabCache();
    if (r.objects > r.unchanged || tabShown) ConsoleLog(ls::AppliedMessage(path, r.objects, ""), 0);
}

void Handle(okay::editor::EditorState& ed, const ls::Change& c) {
    State& s = S();
    ls::Situation sit;
    sit.kind = ls::KindOf(c.path);
    sit.change = c.kind;
    sit.playing = ed.isPlaying();
    if (sit.kind == ls::FileKind::Graph) { const vsed::VsEditState* t = FindTab(c.path); sit.unsavedInEditor = t && t->g.dirty; }
    else if (sit.kind == ls::FileKind::Script) { sit.unsavedInEditor = ScriptTabHasUnsaved(c.path); sit.tabAsksItself = true; }
    switch (ls::Decide(sit)) {
        case ls::Action::ApplyNow: Apply(ed, c.path, sit.kind); break;
        case ls::Action::ApplyAfterPlay: s.waiting.Add(c); ConsoleLog(ls::AfterPlayMessage(c.path), 1); break;
        case ls::Action::Notify: ConsoleLog(ls::RemovedMessage(c.path), 1); break;
        case ls::Action::Ask: {
            for (const Question& q : s.questions) if (ls::SamePath(q.path, c.path)) return;
            Question q; q.path = c.path; q.kind = sit.kind;
            s.questions.push_back(q);
            break;
        }
    }
}

/// A script, a graph, or a folder (what has no extension): the other files do not matter to the programs.
bool Relevant(const std::string& p) { return ls::KindOf(p) != ls::FileKind::Other || ls::FileName(p).find('.') == std::string::npos; }

void WriteNotice(const std::string& root, bool removed, const std::string& from, const std::string& to) {
    if (root.empty() || !Relevant(from)) return;
    const std::string file = ls::NoticeFile(root);
    std::string old;
    ls::ReadAll(file, old);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ec);
    std::string err;
    okayproj::WriteTextAtomic(file, ls::AppendNotice(old, removed, from, to), &err);   // (a failure only means the programs are not told)
}

} // namespace

void ScriptLiveSyncTick(okay::editor::EditorState& ed) {
    State& s = S();
    s.ed = &ed;
    const double now = Now();
    if (s.project != ed.projectDir()) { s.project = ed.projectDir(); s.watcher.SetFiles({}); s.waiting.Take(); s.questions.clear(); s.nextList = 0; }
    if (now >= s.nextList) {   // the list of files to watch: what the objects run and what the Visual Script window has open
        s.nextList = now + 2.0;
        std::vector<std::string> files;
        ls::CollectUsedFiles(ed.scene(), files);
        for (const auto& t : vsed::Session().tabs) if (t && !t->g.path.empty()) files.push_back(t->g.path);
        s.watcher.SetFiles(files);
    }
    const bool playing = ed.isPlaying();
    for (const ls::Change& c : s.watcher.Tick(now)) Handle(ed, c);
    if (s.wasPlaying && !playing)   // Play ended: what was saved meanwhile applies now
        for (const ls::Change& c : s.waiting.Take()) if (c.kind != ls::ChangeKind::Removed) Apply(ed, c.path, ls::KindOf(c.path));
    s.wasPlaying = playing;
}

void ScriptLiveSyncDrawPrompt() {
    State& s = S();
    if (s.questions.empty() || !s.ed) return;
    Question& q = s.questions.front();
    ImGui::OpenPopup("Changed outside the editor##livesync");
    ImGui::SetNextWindowSize(ImVec2(560, q.compare ? 420 : 170), ImGuiCond_Appearing);
    bool open = true;
    if (!ImGui::BeginPopupModal("Changed outside the editor##livesync", &open, ImGuiWindowFlags_NoSavedSettings)) { if (!open) s.questions.erase(s.questions.begin()); return; }
    ImGui::TextWrapped("%s was saved by another program, and the graph in the Visual Script window has changes you have not saved.",
                       ls::FileName(q.path).c_str());
    ImGui::TextWrapped("Keep Mine leaves your graph as it is (saving it writes over the other change). Use Theirs loads the saved file and "
                       "drops your unsaved changes.");
    vsed::VsEditState* tab = FindTab(q.path);
    bool done = false;
    if (ImGui::Button("Keep Mine")) {
        s.watcher.Acknowledge(q.path);
        ConsoleLog(ls::KeptMineMessage(q.path), 1);
        done = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Use Theirs")) {
        if (tab) ReloadTab(*tab);
        s.watcher.Acknowledge(q.path);
        if (s.ed) Apply(*s.ed, q.path, q.kind);
        done = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(q.compare ? "Hide Compare" : "Compare")) q.compare = !q.compare;
    if (q.compare && tab) {
        std::string theirs;
        ls::ReadAll(q.path, theirs);
        ImGui::BeginChild("##livesync_diff", ImVec2(0, 0), true);
        int shown = 0;
        for (const scriptide::DiffLine& l : scriptide::LineDiff(ls::WithoutCr(theirs), tab->g.toText())) {   // - only in the saved file, + only in yours
            if (l.op == ' ') continue;
            ImGui::TextColored(l.op == '+' ? ImVec4(0.5f, 0.9f, 0.5f, 1) : ImVec4(0.95f, 0.5f, 0.5f, 1), "%c %s", l.op, l.text.c_str());
            if (++shown > 400) { ImGui::TextDisabled("... more lines differ"); break; }
        }
        if (shown == 0) ImGui::TextDisabled("The two have the same text.");
        ImGui::EndChild();
    }
    if (done) { ImGui::CloseCurrentPopup(); s.questions.erase(s.questions.begin()); }
    ImGui::EndPopup();
}

void ScriptLiveSyncNotifyMoved(const std::string& projectRoot, const std::vector<std::pair<std::string, std::string>>& moved) {
    State& s = S();
    for (const auto& m : moved) {
        s.watcher.ForgetUnder(m.first);   // the editor did it: no "deleted" message for the old path
        WriteNotice(projectRoot, false, m.first, m.second);
    }
    s.nextList = 0;   // the list is made again on the next frame, with the new paths
}

void ScriptLiveSyncNotifyRemoved(const std::string& projectRoot, const std::vector<std::string>& paths) {
    State& s = S();
    for (const std::string& p : paths) {
        s.watcher.ForgetUnder(p);
        WriteNotice(projectRoot, true, p, std::string());
    }
}

} // namespace oked
