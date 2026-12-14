// Run, not just compile: the editor's AI chat (editor/AutomationPanel.cpp, the Connect to Claude window's AI Agent tab)
// drawn headless with OkayUI through the probe imgui.h, against a fake Messages API that streams its answers a few bytes
// per frame (no network, no key). A question and its answer, a follow-up with a code block (pictured while it streams),
// a change that waits for Allow / Deny and makes a cube once allowed, and the Settings page.
// OKAY_AI_CHAT_SHOTS=<folder>: the pictures are also written there as PNG (screenshots for people). No golden images:
// the checks are on the chat's state and on the pictures not being empty.
// OKAY_AI_CHAT_OLD_PANEL (a compile definition): the window as it was before the chat (one task box), for a picture only.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"

#include "AutomationEditor.hpp"
#include "imgui.h"
#include "okay/Automation/Agent.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Core/Time.hpp"

#include <cstdlib>
#include <deque>
#include <memory>
#include <string>

namespace oked { float g_uiScaleAll = 1.0f; }   // the UI scale main.cpp keeps (oked::UiPx in editor/EditorWidgets.cpp); 100% here

using namespace okayuitest;
namespace oa = oked::automation;
namespace automation = okay::automation;

namespace {

std::string Sse(const char* name, const std::string& data) { return std::string("event: ") + name + "\ndata: " + data + "\n\n"; }
std::string JsonText(const std::string& s) { return okay::json::Write(okay::json::Value::Str(s)); }

/// One streamed answer: some text, optionally a tool_use, the usage.
std::string Answer(const std::string& text, const std::string& toolName = std::string(), const std::string& toolInput = std::string()) {
    std::string out = Sse("message_start", R"({"type":"message_start","message":{"id":"msg_x","type":"message","role":"assistant","content":[],"usage":{"input_tokens":1180,"output_tokens":1,"cache_read_input_tokens":2400}}})");
    out += Sse("content_block_start", R"({"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}})");
    for (std::size_t i = 0; i < text.size(); i += 7)
        out += Sse("content_block_delta", R"({"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":)" + JsonText(text.substr(i, 7)) + "}}");
    out += Sse("content_block_stop", R"({"type":"content_block_stop","index":0})");
    if (!toolName.empty()) {
        out += Sse("content_block_start", R"({"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_1","name":")" + toolName + R"(","input":{}}})");
        out += Sse("content_block_delta", R"({"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":)" + JsonText(toolInput) + "}}");
        out += Sse("content_block_stop", R"({"type":"content_block_stop","index":1})");
    }
    out += Sse("message_delta", std::string(R"({"type":"message_delta","delta":{"stop_reason":")") + (toolName.empty() ? "end_turn" : "tool_use") + R"("},"usage":{"output_tokens":164}})");
    out += Sse("message_stop", R"({"type":"message_stop"})");
    return out;
}

/// The fake API: each request gets the next scripted answer, `perPoll` bytes at a time.
struct Script {
    std::deque<std::string> answers;
    std::size_t perPoll = 90;
    int requests = 0;
};
Script& TheScript() { static Script s; return s; }

struct SlowStream : automation::AgentTransport {
    std::string body;
    std::size_t given = 0;
    bool active = false;
    void Start(const automation::AgentHttpRequest&) override {
        Script& s = TheScript();
        ++s.requests;
        body = s.answers.empty() ? Answer("(no scripted answer)") : s.answers.front();
        if (!s.answers.empty()) s.answers.pop_front();
        given = 0;
        active = true;
    }
    bool PollChunk(std::string& out) override {
        if (!active || given >= body.size()) return false;
        const std::size_t n = std::min(TheScript().perPoll, body.size() - given);
        out.append(body, given, n);
        given += n;
        return true;
    }
    bool Poll(automation::AgentHttpResponse& out) override {
        if (!active || given < body.size()) return false;
        active = false;
        out.reached = true;
        out.status = 200;
        out.body = body;
        return true;
    }
    void Abort() override { active = false; }
};

void Shot(const char* name, const Bitmap& b) {
    const char* dir = std::getenv("OKAY_AI_CHAT_SHOTS");
    if (!dir || !*dir) return;
    const std::string path = std::string(dir) + "/" + name + ".png";
    if (!WritePng(path, b)) std::cerr << "  could not write " << path << "\n";
    else std::cout << "  picture: " << path << "\n";
}

}  // namespace

int main() {
    RUN_SUITE("port probe: the AI chat window (Connect to Claude > AI Agent) runs headless against a fake streaming API");
    okay::Log::console = false;
    okay::Game::Reset();
    okay::Time::ResetForTesting();
    automation::InstallLogRing();
    Reset();
    const float W = 820, H = 700;   // the window's first size (DrawConnectPanel sets it)
    Sim s(W, H);
    okay::editor::EditorState ed;
    oa::EditorAgent& ea = oa::TheEditorAgent();
    ea.findKey = [](std::string* src) { if (src) *src = "a test key"; return std::string("fake-test-key"); };
    ea.makeTransport = [] { return std::unique_ptr<automation::AgentTransport>(new SlowStream()); };
    ea.checkClaudeCode = [] { oa::ClaudeCodeStatus st; st.message = "Claude Code was not found (test)."; return st; };
    ea.settings.backend = automation::AgentBackend::Api;
    ea.claudeChecked = true;
    oa::PanelFlag() = true;
    auto ui = [&] {
        oa::AgentFrame(ed);
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        oa::DrawConnectPanel(ed, std::string());
    };
    auto settle = [&](int maxFrames) { for (int i = 0; i < maxFrames && ea.Running() && !(ea.agent && ea.agent->WaitingStep()); ++i) s.Frame(ui); s.Frames(2, ui); };
    s.Frames(4, ui);

#if defined(OKAY_AI_CHAT_OLD_PANEL)
    // The window before the chat: one task box, settings, Run; then a task done with its plan and steps.
    Shot("ai-01-baseline", s.Draw(28, 30, 36));
    TheScript().answers.push_back(Answer("1. Make a cube\n2. Put it at 0, 2, 0", "object_create", R"({"kind":"cube","name":"Cube","position":{"x":0,"y":2,"z":0}})"));
    TheScript().answers.push_back(Answer("Made a cube at 0, 2, 0."));
    ea.settings.askFirst = false;
    std::string err;
    CHECK(ea.Start(ed, "add a cube at 0,2,0", err));
    settle(400);
    Shot("ai-01b-baseline-after-a-task", s.Draw(28, 30, 36));
    CHECK(ea.agent && ea.agent->state() == automation::Agent::State::Done);
#else
    const Bitmap& empty = s.Draw(28, 30, 36);
    CHECK(CountNot(empty, 0, 0, (int)W, (int)H, Rgba(28, 30, 36)) > 20000);

    // 1. A question, typed and sent with Enter; the answer streams in.
    TheScript().answers.push_back(Answer("A **prefab** is a saved object you can reuse:\n\n- make it once (a door, an enemy, a coin)\n"
                                         "- drop as many copies as you like into scenes\n- change the prefab and every copy follows\n\n"
                                         "Make one by dragging an object from the Hierarchy into the Project panel."));
    s.Type("What is a prefab?");
    s.Frame(ui);
    s.Tap(Key_Enter, ui);
    CHECK(ea.Running());
    settle(400);
    okay::automation::chat::Conversation* c = ea.chats.Current();
    CHECK(c && c->messages.size() == 2 && c->messages[0].text == "What is a prefab?" && c->messages[1].text.find("A **prefab**") == 0);
    CHECK(c && c->title == "What is a prefab?");

    // 2. A follow-up whose answer has a code block: pictured half-way through, then whole.
    TheScript().answers.push_back(Answer("Here is a small script that **spins** the object it is on:\n\n```okayscript\nvar speed = 90  // degrees per second\n\n"
                                         "func update(dt) {\n    transform.rotate(0, speed * dt, 0)\n}\n```\n\nAdd it with **Add Component > Script**, "
                                         "press **Play**, and change `speed` to make it faster."));
    TheScript().perPoll = 40;
    s.Type("write a script that spins an object");
    s.Frame(ui);
    s.Tap(Key_Enter, ui);
    for (int i = 0; i < 26 && ea.Running(); ++i) s.Frame(ui);
    CHECK(ea.Running() && c && c->messages.size() == 4 && c->messages[3].streaming && !c->messages[3].text.empty());
    Shot("ai-03-streaming", s.Draw(28, 30, 36));
    settle(800);
    CHECK(c && c->messages.size() == 4 && !c->messages[3].streaming && c->messages[3].text.find("```okayscript") != std::string::npos);
    CHECK(ea.agent && ea.agent->history().array.size() == 4);   // the follow-up went with the first question and answer
    s.Frames(3, ui);
    const Bitmap& chat = s.Draw(28, 30, 36);
    CHECK(CountNot(chat, 0, 0, (int)W, (int)H, Rgba(28, 30, 36)) > 60000);
    Shot("ai-02-chat", chat);

    // 3. A change: Claude asks first; the card shows Allow / Allow all this chat / Deny; allowed, the cube is made.
    TheScript().perPoll = 200;
    TheScript().answers.push_back(Answer("I'll add a cube at (0, 2, 0).", "object_create", R"({"kind":"cube","name":"Cube","position":{"x":0,"y":2,"z":0}})"));
    TheScript().answers.push_back(Answer("Done: a **Cube** now stands at `(0, 2, 0)`. Press Ctrl+Z to take it back."));
    ea.settings.askFirst = true;
    s.Type("add a cube at 0,2,0");
    s.Frame(ui);
    s.Tap(Key_Enter, ui);
    settle(400);
    CHECK(ea.agent && ea.agent->WaitingStep() && ea.agent->WaitingStep()->command == "object.create");
    CHECK(!ed.scene().Find("Cube"));
    s.Frames(3, ui);
    Shot("ai-05-permission", s.Draw(28, 30, 36));
    ea.agent->Approve(true);
    settle(400);
    s.Frames(3, ui);
    CHECK(ed.scene().Find("Cube") && c && c->messages.size() == 6 && c->messages[5].steps.size() == 1 && c->messages[5].undoSteps == 1);
    Shot("ai-06-after-allow", s.Draw(28, 30, 36));

    // 4. The Settings page.
    oa::ChatSettingsOpen() = true;
    s.Frames(3, ui);
    const Bitmap& settings = s.Draw(28, 30, 36);
    CHECK(CountNot(settings, 0, 0, (int)W, (int)H, Rgba(28, 30, 36)) > 30000);
    Shot("ai-04-settings", settings);
    oa::ChatSettingsOpen() = false;
    CHECK(TheScript().requests == 4);   // the prefab, the script, the cube (tool_use), the answer after the tool ran
#endif
    ea.agent.reset();
    ea.host.reset();
    ea.ed = nullptr;
    TEST_MAIN_RESULT();
}
