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

    std::string source;
    const bool haveKey = !a.findKey(&source).empty();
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
    ImGui::TextColored(kMuted, "Key: %s.", source.c_str());
    if (source.find("saved") != std::string::npos) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Forget key")) note = okay::automation::SaveAgentKey("") ? "The saved key was removed." : "The saved key could not be removed.";
    }

    const bool running = a.Running();
    ImGui::Spacing();
    ImGui::TextUnformatted("What should the agent do?");
    ImGui::InputTextMultiline("##agenttask", task, sizeof task, ImVec2(-FLT_MIN, 64.0f));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("For example: \"Make a small arena: a ground, four stone pillars in the corners and a warm light.\"");

    // Settings: how much it may do on its own.
    bool ask = a.settings.askFirst;
    if (ImGui::RadioButton("Ask before changing anything", ask)) a.settings.askFirst = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Each step that would change the scene or files waits for Allow or Skip. Looking around never waits.");
    ImGui::SameLine();
    if (ImGui::RadioButton("Auto", !ask)) a.settings.askFirst = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Steps run without asking, until the task is done or a limit below is reached.");
    ImGui::SameLine();
    ImGui::Checkbox("Allow scripts without asking", &a.settings.allowScripts);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("script.run (OkayScript, Lua or JavaScript run inside the editor) asks every time unless this is ticked.");
    ImGui::SetNextItemWidth(90.0f);
    ImGui::InputInt("Step limit", &a.settings.maxSteps, 1, 10);
    if (a.settings.maxSteps < 1) a.settings.maxSteps = 1;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The run stops after this many commands.");
    ImGui::SameLine();
    float cost = (float)a.settings.maxCostUsd;
    ImGui::SetNextItemWidth(90.0f);
    if (ImGui::InputFloat("Cost limit ($)", &cost, 0.5f, 1.0f, "%.2f")) a.settings.maxCostUsd = cost < 0.05f ? 0.05f : cost;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The run stops when its estimated price (from the model's list price) reaches this.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::InputText("Model", model, sizeof model)) a.settings.model = model;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Claude model id (the newest by default).");

    ImGui::Spacing();
    if (running) ImGui::BeginDisabled();
    if (ImGui::Button("Run")) {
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
    char line[256];
    std::snprintf(line, sizeof line, "%s  -  %d steps, %lld tokens, about $%.2f", Agent::StateName(g.state()), (int)g.steps().size(),
                  g.tokensUsed(), g.costUsd());
    const ImVec4 stateColor = g.state() == Agent::State::Failed ? kBad : g.state() == Agent::State::Done ? kGood
                            : g.state() == Agent::State::WaitingApproval ? kAsk : kMuted;
    ImGui::TextColored(stateColor, "%s", line);
    if (!g.error().empty() && g.state() != Agent::State::Done) ImGui::TextWrapped("%s", g.error().c_str());

    if (const AgentStep* w = g.WaitingStep()) {
        ImGui::Spacing();
        ImGui::TextColored(kAsk, "Step %d wants to run %s", w->index, w->command.c_str());
        std::string params = okay::json::Write(w->params);
        if (params.size() > 400) params = params.substr(0, 400) + "...";
        ImGui::TextWrapped("%s", params.c_str());
        if (ImGui::Button("Allow")) a.agent->Approve(true);
        ImGui::SameLine();
        if (ImGui::Button("Allow all")) a.agent->Approve(true, true);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Allow this step and the rest of this run without asking (scripts still ask).");
        ImGui::SameLine();
        if (ImGui::Button("Skip")) a.agent->Approve(false);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Do not run this step; Claude is told you said no and goes on.");
    }
    if (!g.plan().empty()) {
        ImGui::Spacing();
        ImGui::TextColored(kMuted, "Plan");
        ImGui::BeginChild("##agentplan", ImVec2(0, 90.0f), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", g.plan().c_str());
        ImGui::EndChild();
    }
    ImGui::TextColored(kMuted, "Steps");
    ImGui::BeginChild("##agentlog", ImVec2(0, 170.0f), ImGuiChildFlags_Borders);
    static std::size_t seen = 0;
    for (const std::string& l : g.log()) ImGui::TextWrapped("%s", l.c_str());
    if (g.log().size() != seen) { seen = g.log().size(); ImGui::SetScrollHereY(1.0f); }
    ImGui::EndChild();
    if (g.state() == Agent::State::Done && !g.finalText().empty() && g.finalText() != g.plan()) {
        ImGui::TextColored(kMuted, "Summary");
        ImGui::TextWrapped("%s", g.finalText().c_str());
    }
}

}  // namespace

void DrawConnectPanel(okay::editor::EditorState& ed, const std::string& exeDir) {
    bool& open = PanelFlag();
    if (!open) return;
    ImGui::SetNextWindowSize(ImVec2(620, 560), ImGuiCond_FirstUseEver);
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
    if (!LinkProject().empty()) ImGui::Text("Project: %s", LinkProject().c_str());
    else if (!ed.projectDir().empty()) ImGui::TextDisabled("Project: %s", ed.projectDir().c_str());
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
    ImGui::TextDisabled("Claude Desktop settings: %s", config.empty() ? "(not found on this computer)" : config.c_str());
    ImGui::TextDisabled("okay program: %s", okayExe.empty() ? "(not found)" : okayExe.c_str());
    if (!note.empty()) { ImGui::Spacing(); ImGui::TextWrapped("%s", note.c_str()); }
    ImGui::EndTabItem();
    ImGui::EndTabBar();
    ImGui::End();
}

}  // namespace oked::automation
