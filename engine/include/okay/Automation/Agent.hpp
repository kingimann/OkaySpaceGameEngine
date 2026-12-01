#pragma once
// The AI agent: a person types a task ("make a small arena with four pillars and a light"), and Claude plans it and does
// it in steps by calling the automation commands (Automation.hpp) in this process: the same table, checks and undo steps
// MCP agents use, with no MCP round trip. The editor's AI Agent panel (View > Automation Link, the Connect to Claude
// window) and `okay agent "<task>" --project P` both run this class.
//
// The model is reached through the Anthropic Messages API (POST /v1/messages with tools: each command a tool, its
// tool_use blocks run here and answered with tool_result blocks, until the model ends its turn). The HTTP request goes
// through an AgentTransport: the real one is the engine's own HTTP client (okay::http::Send: WinHTTP on Windows, our
// own HTTP/1.1 + TLS client on Linux) on a worker of the engine's job system, so the editor's frame never waits; tests
// hand in a fake one. No SDK.
//
// Safety and limits, by design:
//   - The API key comes from the ANTHROPIC_API_KEY environment variable or the per-user protected secret file
//     (SaveAgentKey: DPAPI on Windows, mode 0600 elsewhere), never from the project; it is never logged or shown.
//   - "Ask before changing anything" (askFirst): every command that changes something waits for Approve(). script.run
//     always waits unless allowScripts is set.
//   - A step limit, a token limit and a cost limit stop the run; Stop() stops it at once (the request is dropped, a
//     running job is cancelled).
//   - Each command is one undo step (as for every caller); UndoRun() takes back every step the run made, newest first.
//   - Only what the commands return is sent: the task, the commands' answers (and screenshots they made). Nothing else
//     of the person's files leaves the computer.
// Nothing here waits: Tick() advances the run (call it once a frame, or in a loop on the command line). No <thread> or
// <mutex> in this header (CLAUDE.md rule 21a).
//
// Written from the Anthropic Messages API's public documentation (request: model, max_tokens, system, tools with
// name / description / input_schema, messages; response: content blocks text / tool_use / thinking, stop_reason, usage;
// tool_result blocks with tool_use_id, content and is_error; the x-api-key and anthropic-version headers). Our own code.
#include "okay/Automation/Automation.hpp"

#include <memory>
#include <string>
#include <vector>

namespace okay::automation {

/// The newest Claude model id (the project's default for AI features); the person can choose another.
inline constexpr const char* kDefaultAgentModel = "claude-opus-5-5";
inline constexpr const char* kAnthropicMessagesUrl = "https://api.anthropic.com/v1/messages";

/// The Messages API address: ANTHROPIC_BASE_URL + "/v1/messages" when that variable is set (a company gateway, as the
/// official tools read it), else kAnthropicMessagesUrl.
std::string DefaultAgentEndpoint();

struct AgentSettings {
    std::string model = kDefaultAgentModel;
    std::string endpoint = DefaultAgentEndpoint();
    int maxSteps = 40;               ///< commands the run may call (read-only ones included)
    long long maxTokens = 600000;    ///< input + output tokens over all requests of the run
    double maxCostUsd = 3.0;         ///< estimated from the model's list price; 0 = no cost limit
    bool askFirst = true;            ///< every command that changes something waits for Approve()
    bool allowScripts = false;       ///< script.run without asking (otherwise it always asks)
    int maxOutputTokens = 16000;     ///< max_tokens of each request
    int resultChars = 60000;         ///< a command's answer is cut to this many characters before it is sent
};

/// One HTTP request and its answer, for AgentTransport.
struct AgentHttpRequest {
    std::string url;
    std::vector<std::string> headers;   ///< "Name: value" lines (the key among them: never log these)
    std::string body;
};
struct AgentHttpResponse {
    bool reached = false;
    long status = 0;
    std::string body;
    std::string error;
};

/// How the agent sends a request. Start sends one (only one at a time); Poll is true once the answer is there.
class AgentTransport {
public:
    virtual ~AgentTransport() = default;
    virtual void Start(const AgentHttpRequest& request) = 0;
    virtual bool Poll(AgentHttpResponse& out) = 0;
    /// Drop the request (its answer is ignored).
    virtual void Abort() = 0;
};
/// The real transport: okay::http::Send on a worker of okay::EngineJobs().
std::unique_ptr<AgentTransport> MakeHttpAgentTransport();

/// The API key and where it came from ("ANTHROPIC_API_KEY", "saved for this user"); "" when there is none.
std::string AgentApiKey(std::string* source = nullptr);
/// The per-user file the key is saved in (protected by the operating system), and saving it ("" removes it).
std::string AgentKeyFile();
bool SaveAgentKey(const std::string& key);

/// The estimated price of `model` in US dollars per million input and output tokens (list prices; 0 when unknown).
void AgentPrices(const std::string& model, double& inputPerMTok, double& outputPerMTok);

struct AgentStep {
    enum class State : std::uint8_t { WaitingApproval, Running, Done, Failed, Skipped };
    int index = 0;
    std::string toolUseId;
    std::string command;
    json::Value params;
    State state = State::Running;
    std::string summary;     ///< one line for the log, in plain words ("Create a cube called "Box" - done")
    std::string plain;       ///< what the step does, in plain words (Describe)
    Result result;
    bool changes = false;    ///< the command can change something (Mutates)
    int undoSteps = 0;       ///< undo entries it recorded
    std::string job;         ///< a long command's job id while it runs
};

class Agent {
public:
    enum class State : std::uint8_t { Idle, Thinking, WaitingApproval, Running, Done, Stopped, Failed };

    Agent(const Registry& registry, Host& host, AgentSettings settings, std::unique_ptr<AgentTransport> transport, std::string apiKey);
    ~Agent();
    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;

    /// Begin a run. False (with error()) when one is running, the task is empty or there is no key.
    bool Start(const std::string& task);
    /// Advance: send the next request, take its answer, run commands, follow jobs. Never waits.
    void Tick();
    /// Stop now: the request is dropped, a running job is cancelled, waiting steps are skipped.
    void Stop();
    /// Answer the step that waits for approval. `always`: do not ask again in this run (scripts still ask unless
    /// allowScripts).
    void Approve(bool yes, bool always = false);
    /// Take back every undo step this run recorded (newest first). False with error() when there is nothing, or the
    /// history no longer ends with the run's steps (something else was done since).
    bool UndoRun();

    State state() const { return m_state; }
    bool Running() const { return m_state == State::Thinking || m_state == State::WaitingApproval || m_state == State::Running; }
    const std::string& task() const { return m_task; }
    const std::string& plan() const { return m_plan; }           ///< the model's first text (its plan)
    const std::string& finalText() const { return m_final; }     ///< its last text (the summary)
    const std::string& error() const { return m_error; }
    const std::vector<AgentStep>& steps() const { return m_steps; }
    /// The live log, one line per event (requests, steps, answers, limits), for the panel and the command line.
    const std::vector<std::string>& log() const { return m_log; }
    const AgentStep* WaitingStep() const;
    long long tokensUsed() const { return m_inTokens + m_outTokens; }
    long long inputTokens() const { return m_inTokens; }
    long long outputTokens() const { return m_outTokens; }
    double costUsd() const;
    int requests() const { return m_requests; }
    int undoSteps() const { return m_undoSteps; }
    const AgentSettings& settings() const { return m_settings; }
    AgentSettings& settings() { return m_settings; }

    /// The request body the next call sends (tests read it): model, max_tokens, system, tools, messages.
    json::Value RequestBody() const;
    /// The commands offered as tools: every command but the aliases and the per-menu-item ops (op.list / op.run reach
    /// those), as Messages API tools {name, description, input_schema}.
    static json::Value ToolsJson(const Registry& registry);
    static const char* StateName(State s);
    /// One command call in plain words, for the person ("Create a cylinder called "Pillar NE" at 4, 1, 4"): a phrase of
    /// its own for the common commands, else the command's summary with its parameters as "name: value".
    static std::string Describe(const Registry& registry, const std::string& command, const json::Value& params);

private:
    void SendRequest();
    void TakeResponse(const AgentHttpResponse& r);
    void RunNextTool();
    void FinishTool(AgentStep& s, Result r);
    void Finish(State s, const std::string& why);
    bool OverLimit(std::string& why) const;
    void Note(const std::string& line);

    const Registry& m_registry;
    Host& m_host;
    AgentSettings m_settings;
    std::unique_ptr<AgentTransport> m_transport;
    std::string m_key;
    State m_state = State::Idle;
    std::string m_task, m_plan, m_final, m_error;
    json::Value m_messages;            ///< the conversation sent each time
    json::Value m_pendingResults;      ///< tool_result blocks of the current turn
    std::vector<std::size_t> m_queue;  ///< steps of the current turn still to run (indexes into m_steps)
    std::vector<AgentStep> m_steps;
    std::vector<std::string> m_log;
    long long m_inTokens = 0, m_outTokens = 0;
    int m_requests = 0;
    int m_undoSteps = 0;
    int m_undoAtStart = -1;
    bool m_askAlways = true;           ///< askFirst, until the person says "always"
    bool m_inFlight = false;
};

} // namespace okay::automation
