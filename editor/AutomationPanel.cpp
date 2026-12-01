// The Connect to Claude window (View > Automation Link), the one home of the editor's AI features, in two tabs:
//   AI Agent         type a task; Claude plans it and does it here step by step with the automation commands
//                    (okay/Automation/Agent.hpp, run by TheEditorAgent in AutomationEditor.cpp): the plan, a live step log,
//                    approval of each change ("Ask before changing anything") or Auto with limits, Stop, Undo this run.
//   Claude apps      the link's switch, "Allow scripts from Automation", setting up Claude Desktop and Claude Code in one
//                    click (shared/ClaudeConnect.hpp, the one copy of that code), and a status line.
// Drawn with the editor's ImGui-named calls (OkayUI underneath). Our own code.
#include "AutomationEditor.hpp"

#include "ClaudeConnect.hpp"
#include "imgui.h"

#include <cstdio>
#include <cstring>

namespace oked::automation {

namespace {

std::string s_exeDir;   // the editor's folder (where okay.exe is looked for), from DrawConnectPanel
const ImVec4 kMuted(0.66f, 0.68f, 0.72f, 1.0f);
const ImVec4 kGood(0.45f, 0.85f, 0.50f, 1.0f);
const ImVec4 kBad(0.96f, 0.50f, 0.45f, 1.0f);
const ImVec4 kAsk(0.98f, 0.82f, 0.40f, 1.0f);

void DrawAgentTab(okay::editor::EditorState& ed) {
    using okay::automation::Agent;
    using okay::automation::AgentStep;
    EditorAgent& a = TheEditorAgent();
    static char task[2048] = "";
    static char keyBuf[256] = "";
    static char model[96] = "";
    static std::string note;
    if (!model[0]) std::snprintf(model, sizeof model, "%s", a.settings.model.c_str());

    a.CheckBackends();
    if (a.okayProgram.empty()) { const std::string o = okay::claudeconnect::FindOkayProgram(s_exeDir); if (!o.empty()) a.okayProgram = {o}; }
    const bool running0 = a.Running();
    // Which way to reach Claude: the person's Claude plan through their Claude Code (the default when it is signed in), or
    // an Anthropic API key.
    {
        using okay::automation::AgentBackend;
        if (running0) ImGui::BeginDisabled();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Use");
        ImGui::SameLine();
        if (ImGui::RadioButton("Claude Code (your Claude plan)", a.settings.backend == AgentBackend::ClaudeCode)) a.settings.backend = AgentBackend::ClaudeCode;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Runs the Claude Code on this computer, signed in with your Claude plan. It works in this editor\nthrough its own commands only (no shell, no other files). No API key is used.");
        ImGui::SameLine();
        if (ImGui::RadioButton("API key", a.settings.backend == AgentBackend::Api)) a.settings.backend = AgentBackend::Api;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Calls the Anthropic API with your API key, billed per token.");
        if (running0) ImGui::EndDisabled();
        if (a.settings.backend == AgentBackend::ClaudeCode) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Check again")) a.CheckBackends(true);
            if (!a.claude.found || !a.claude.signedIn) {
                ImGui::TextColored(kAsk, "%s", a.claude.found ? "Claude Code is not signed in." : "Claude Code was not found on this computer.");
                ImGui::TextWrapped("%s", a.claude.message.c_str());
                ImGui::TextColored(kMuted, "Or choose API key above.");
                return;
            }
            ImGui::TextColored(kMuted, "%s", a.claude.message.c_str());
        }
    }
    std::string source;
    const bool haveKey = a.settings.backend == okay::automation::AgentBackend::ClaudeCode || !a.findKey(&source).empty();
    if (!haveKey) {
        ImGui::TextWrapped("The AI Agent does a task in this editor for you: you type what you want, Claude plans it and does it "
                           "step by step with the editor's own commands. Every step is one Undo step.");
        ImGui::Spacing();
        ImGui::TextColored(kAsk, "To connect, it needs an Anthropic API key (from console.anthropic.com).");
        ImGui::TextWrapped("Either set ANTHROPIC_API_KEY before starting the editor, or paste a key here and save it. A saved key is kept "
                           "for this computer's user only, protected by the operating system; it is never written into a project.");
        ImGui::SetNextItemWidth(-90.0f);
        ImGui::InputTextWithHint("##agentkey", "sk-ant-...", keyBuf, sizeof keyBuf, ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save key") && keyBuf[0]) {
            note = okay::automation::SaveAgentKey(keyBuf) ? "Key saved for this user." : "The key could not be saved.";
            std::memset(keyBuf, 0, sizeof keyBuf);
        }
        ImGui::Spacing();
        ImGui::TextColored(kMuted, "No key? Claude Desktop or Claude Code can work in this editor with your Claude plan instead:");
        ImGui::TextColored(kMuted, "see the Claude apps tab.");
        if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
        return;
    }
    if (!source.empty()) ImGui::TextColored(kMuted, "Key: %s.", source.c_str());
    if (source.find("saved") != std::string::npos) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Forget key")) note = okay::automation::SaveAgentKey("") ? "The saved key was removed." : "The saved key could not be removed.";
    }

    const bool running = a.Running();
    ImGui::Spacing();
    ImGui::TextUnformatted("What should the agent do?");
    // A box that wraps its words and grows with the text up to six lines, then scrolls. Enter adds a line; Ctrl+Enter runs.
    bool runNow = false;
    {
        const float width = ImGui::GetContentRegionAvail().x;
        const float charW = ImGui::CalcTextSize("abcdefghijklmnopqrstuvwxyz").x / 26.0f;
        int lines = 1;
        int col = 0;
        const int perLine = charW > 0.0f ? (int)((width - 16.0f) / charW) : 60;
        for (const char* p = task; *p; ++p) {
            if (*p == '\n' || ++col >= perLine) { ++lines; col = 0; }
        }
        lines = lines < 3 ? 3 : lines > 6 ? 6 : lines;
        const float h = (float)lines * ImGui::GetTextLineHeightWithSpacing() + 12.0f;
        // EnterReturnsTrue without CtrlEnterForNewLine: Enter breaks the line, Ctrl+Enter answers true (and adds nothing).
        runNow = ImGui::InputTextMultiline("##agenttask", task, sizeof task, ImVec2(-FLT_MIN, h),
                                           ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_EnterReturnsTrue);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("For example: \"Make a small arena: a ground, four stone pillars in the corners and a warm light.\"\nEnter adds a line; Ctrl+Enter runs.");

    // Settings: how much it may do on its own (folded away while a run goes on, so its plan and steps have the room).
    ImGui::SetNextItemOpen(!running, ImGuiCond_Always);
    const bool showSettings = ImGui::CollapsingHeader(running ? "Settings (locked while it runs)" : "Settings");
    if (showSettings) {
    bool ask = a.settings.askFirst;
    if (ImGui::RadioButton("Ask before changing anything", ask)) a.settings.askFirst = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Each step that would change the scene or files waits for Allow or Skip. Looking around never waits.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Auto", !ask)) a.settings.askFirst = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Steps run without asking, until the task is done or a limit below is reached.");
    ImGui::SameLine();
    ImGui::Checkbox("Allow scripts without asking", &a.settings.allowScripts);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("script.run (OkayScript, Lua or JavaScript run inside the editor) asks every time unless this is ticked.");
    // The limits, each with its label in front (the +/- buttons of a number field leave no room for a label after it).
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Step limit");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::InputInt("##agentsteps", &a.settings.maxSteps, 1, 10);
    if (a.settings.maxSteps < 1) a.settings.maxSteps = 1;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The run stops after this many commands.");
    const bool onPlan = a.settings.backend == okay::automation::AgentBackend::ClaudeCode;
    if (!onPlan) {
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::TextUnformatted("Cost limit ($)");
    ImGui::SameLine();
    float cost = (float)a.settings.maxCostUsd;
    ImGui::SetNextItemWidth(130.0f);
    if (ImGui::InputFloat("##agentcost", &cost, 0.5f, 1.0f, "%.2f")) a.settings.maxCostUsd = cost < 0.05f ? 0.05f : cost;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The run stops when its estimated price (from the model's list price) reaches this.");
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Model");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(240.0f);
    if (ImGui::InputText("##agentmodel", model, sizeof model)) a.settings.model = model;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Claude model id (the newest by default).");
    }

    ImGui::Spacing();
    if (running) ImGui::BeginDisabled();
    if (ImGui::Button("Run") || (runNow && !running)) {
        std::string err;
        if (!a.Start(ed, task, err)) note = err; else note.clear();
    }
    if (running) ImGui::EndDisabled();
    ImGui::SameLine();
    if (!running) ImGui::BeginDisabled();
    if (ImGui::Button("Stop")) a.agent->Stop();
    if (!running) ImGui::EndDisabled();
    ImGui::SameLine();
    const bool canUndo = a.agent && !running && a.agent->undoSteps() > 0;
    if (!canUndo) ImGui::BeginDisabled();
    if (ImGui::Button("Undo this run")) { if (!a.agent->UndoRun()) note = a.agent->error(); else note = "The run's changes were undone."; }
    if (!canUndo) ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Take back every step the agent made in this run, newest first (Edit > Undo does them one by one).");
    if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
    if (!a.agent) return;

    const Agent& g = *a.agent;
    ImGui::Separator();
    // "Thinking... · step 3 · 2,700 tokens · about $0.02"
    auto grouped = [](long long n) {
        std::string d = std::to_string(n), out;
        for (std::size_t i = 0; i < d.size(); ++i) { if (i && (d.size() - i) % 3 == 0) out += ','; out += d[i]; }
        return out;
    };
    char cost[32];
    std::snprintf(cost, sizeof cost, "%.2f", g.costUsd());
    const std::string line = std::string(Agent::StateName(g.state())) + "  \xC2\xB7  step " + std::to_string(g.steps().size()) + "  \xC2\xB7  " +
                             grouped(g.tokensUsed()) + " tokens  \xC2\xB7  " + (g.onPlan() ? std::string("on your Claude plan") : "about $" + std::string(cost));
    const ImVec4 stateColor = g.state() == Agent::State::Failed ? kBad : g.state() == Agent::State::Done ? kGood
                            : g.state() == Agent::State::WaitingApproval ? kAsk : kMuted;
    ImGui::TextColored(stateColor, "%s", line.c_str());
    if (!g.error().empty() && g.state() != Agent::State::Done) ImGui::TextWrapped("%s", g.error().c_str());

    if (const AgentStep* w = g.WaitingStep()) {
        ImGui::Spacing();
        ImGui::TextColored(kAsk, "Step %d wants to:", w->index);
        ImGui::TextWrapped("%s", w->plain.c_str());
        if (ImGui::Button("Allow")) a.agent->Approve(true);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Run this step.");
        ImGui::SameLine();
        if (ImGui::Button("Allow all")) a.agent->Approve(true, true);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Allow this step and the rest of this run without asking (scripts still ask).");
        ImGui::SameLine();
        if (ImGui::Button("Skip")) a.agent->Approve(false);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Do not run this step; Claude is told you said no and goes on.");
        ImGui::SameLine();
        static bool details = false;
        ImGui::Checkbox("Details", &details);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show the command and its exact parameters.");
        if (details && g.WaitingStep()) {
            std::string params = okay::json::Write(g.WaitingStep()->params);
            if (params.size() > 600) params = params.substr(0, 600) + "...";
            ImGui::TextColored(kMuted, "%s", g.WaitingStep()->command.c_str());
            ImGui::TextWrapped("%s", params.c_str());
        }
    }
    // The plan, the steps and the summary scroll together in the rest of the window.
    ImGui::Spacing();
    ImGui::BeginChild("##agentrun", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (!g.plan().empty()) {
        ImGui::TextColored(kMuted, "Plan");
        ImGui::TextWrapped("%s", g.plan().c_str());
        ImGui::Spacing();
    }
    ImGui::TextColored(kMuted, "Steps");
    static std::size_t seen = 0;
    for (const std::string& l : g.log()) {
        if (l.rfind("Claude: ", 0) == 0 && g.plan().size() && l.compare(8, std::string::npos, g.plan()) == 0) continue;   // the plan, shown above
        ImGui::TextWrapped("%s", l.c_str());
    }
    if (g.state() == Agent::State::Done && !g.finalText().empty() && g.finalText() != g.plan()) {
        ImGui::Spacing();
        ImGui::TextColored(kGood, "Summary");
        ImGui::TextWrapped("%s", g.finalText().c_str());
    }
    if (g.log().size() != seen) { seen = g.log().size(); ImGui::SetScrollHereY(1.0f); }
    ImGui::EndChild();
}

}  // namespace

void DrawConnectPanel(okay::editor::EditorState& ed, const std::string& exeDir) {
    s_exeDir = exeDir;
    bool& open = PanelFlag();
    if (!open) return;
    ImGui::SetNextWindowSize(ImVec2(640, 700), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Connect to Claude", &open)) { ImGui::End(); return; }
    if (!ImGui::BeginTabBar("##claudetabs")) { ImGui::End(); return; }
    if (ImGui::BeginTabItem("AI Agent")) {
        DrawAgentTab(ed);
        ImGui::EndTabItem();
    }
    if (!ImGui::BeginTabItem("Claude apps")) { ImGui::EndTabBar(); ImGui::End(); return; }
    static std::string note;   // what the last button did
    const std::string okayExe = okay::claudeconnect::FindOkayProgram(exeDir);

    ImGui::Checkbox("Automation Link", &LinkFlag());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Let an AI agent (Claude) work in this editor through okay mcp: its scene, selection, Undo and Play.\n"
                          "This computer only (127.0.0.1), with a new secret token each time. Remembered.");
    ImGui::Checkbox("Allow scripts from Automation", &ScriptsFlag());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Let the agent run OkayScript, Lua or JavaScript here (script.run). Each run is one Undo step and\n"
                          "writes a line in the Console. Lua and JavaScript have no file, network or program access.");

    ImGui::Separator();
    const std::string status = LinkStatus();
    ImGui::TextUnformatted(status.empty() ? "Automation link off." : status.c_str());
    ImGui::PushTextWrapPos(0.0f);   // long folder names wrap instead of running past the window's edge
    if (!LinkProject().empty()) ImGui::Text("Project: %s", LinkProject().c_str());
    else if (!ed.projectDir().empty()) ImGui::TextDisabled("Project: %s", ed.projectDir().c_str());
    ImGui::PopTextWrapPos();
    ImGui::Text("Agents connected: %d", LinkClients());
    ImGui::Text("Last command: %s", LinkLastCommand().empty() ? "none yet" : LinkLastCommand().c_str());

    ImGui::Separator();
    const std::string config = okay::claudeconnect::DesktopConfigPath();
    if (ImGui::Button("Set up Claude Desktop")) {
        const okay::claudeconnect::SetupResult r = okay::claudeconnect::AddToDesktopConfig(config, okayExe);
        note = r.message;
        if (r.ok) LinkFlag() = true;   // Claude needs the link on to find this editor
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Adds (or updates) only the \"okayspace\" server in Claude Desktop's settings file, keeps everything else,\n"
                          "and saves a copy of the old file first (claude_desktop_config.json.bak). It also turns the link on.");
    ImGui::SameLine();
    if (ImGui::Button("Copy Claude Code command")) {
        if (okayExe.empty()) note = "The okay program (okay.exe) was not found beside the editor or in its Tools folder.";
        else {
            const std::string line = okay::claudeconnect::ClaudeCodeCommand(okayExe);
            ImGui::SetClipboardText(line.c_str());
            note = "Copied: " + line + "  (paste it into a terminal, then start Claude Code in any folder).";
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Claude Desktop settings: %s", config.empty() ? "(not found on this computer)" : config.c_str());
    ImGui::TextDisabled("okay program: %s", okayExe.empty() ? "(not found)" : okayExe.c_str());
    ImGui::PopTextWrapPos();
    if (!note.empty()) { ImGui::Spacing(); ImGui::TextWrapped("%s", note.c_str()); }
    ImGui::EndTabItem();
    ImGui::EndTabBar();
    ImGui::End();
}

}  // namespace oked::automation
