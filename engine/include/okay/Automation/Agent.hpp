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
//   - The API key comes from the OKAY_AI_API_KEY or ANTHROPIC_API_KEY environment variable or the per-user protected secret file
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
#include "okay/Automation/Chat.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay::automation {

/// The newest Claude model id (the project's default for AI features); the person can choose another.
inline constexpr const char* kDefaultAgentModel = "claude-opus-5-5";
inline constexpr const char* kAnthropicMessagesUrl = "https://api.anthropic.com/v1/messages";

/// Which way the agent reaches Claude.
enum class AgentBackend : std::uint8_t {
    Api,          ///< the Anthropic Messages API with an API key (billed per token)
    ClaudeCode,   ///< the person's own Claude Code (`claude -p`), on their Claude plan; it calls the editor through okay mcp
};

/// The Messages API address: ANTHROPIC_BASE_URL + "/v1/messages" when that variable is set (a company gateway, as the
/// official tools read it), else kAnthropicMessagesUrl.
std::string DefaultAgentEndpoint();

struct AgentSettings {
    std::string model = kDefaultAgentModel;
    std::string endpoint = DefaultAgentEndpoint();
    int maxSteps = 40;               ///< commands the run may call (read-only ones included)
    long long maxTokens = 200000;    ///< input + output tokens over all requests of the run (was 600000)
    double maxCostUsd = 1.0;         ///< estimated from the model's list price; 0 = no cost limit (was 3.0)
    bool askFirst = true;            ///< every command that changes something waits for Approve()
    bool allowScripts = false;       ///< script.run without asking (otherwise it always asks)
    int maxOutputTokens = 16000;     ///< max_tokens of each request
    AgentBackend backend = AgentBackend::Api;
    /// Claude Code: the program (argv[0] = the claude program, or an interpreter and a script for a test) and the MCP
    /// server it starts to reach this editor (the okay program and its arguments, `mcp --editor` added by the agent).
    std::vector<std::string> claudeProgram;
    std::vector<std::string> okayProgram;
    int resultChars = 8000;          ///< a command's answer is cut to this many characters before it is sent (was 60000)
    /// Command answers are made smaller before they are first sent (CompactResult): only the data (no {ok, data}
    /// wrapper), numbers rounded to 4 decimals (0.30000001 is 0.3), empty child lists left out, a long text already sent
    /// in this reply written as a short note, three or more objects with the same keys written as {columns, rows}, and a
    /// list longer than `resultItems` cut with a note saying how many more there are. Sized before the first request that carries them, so nothing in the conversation is edited later.
    bool compactResults = true;
    int resultItems = 50;
    /// Old command answers: when a follow-up starts and the history is over this many tokens (bytes / 4), the answers
    /// older than the last `keepResults` tool calls are replaced by a short note and every thinking block is taken out,
    /// once (0 = never). Was 40000.
    long long trimHistoryTokens = 20000;
    int keepResults = 3;
    /// During a reply the history is never edited here (Claude's thinking is tied to the exact history before it, so
    /// an edit would make it invalid): instead the request asks the API to clear old command answers on its side (context
    /// editing, clear_tool_uses) once a request is over `clearOverTokens` input tokens, keeping the newest `keepResults`
    /// calls (and every call of the latest turn), and only when that clears at least `clearAtLeast` tokens, so the cached
    /// conversation is rewritten rarely. 0 = never.
    long long clearOverTokens = 30000;
    long long clearAtLeast = 8000;
    /// The chat's options (Chat.hpp): reply length, custom instructions, which tools are offered (chat only, look only,
    /// look and change; tool groups), effort, temperature, streaming. Fewer tools mean fewer tokens on every request.
    chat::ChatSettings chat;
    /// What the model is told about the world it builds in (units, axes, the shapes with their sizes, the build - check -
    /// look - fix loop): the command table's Registry::WorldNotes (EngineRegistrySummary), filled in by the Agent when
    /// left empty. Sent after the short system prompt whenever tools are offered.
    std::string worldNotes;
    /// Pictures (screenshots) kept when a follow-up starts: the older ones are replaced by a short note (and the thinking
    /// blocks taken out) so a long chat does not send every old picture again with each request (0 = keep all). During a
    /// reply old pictures leave with the old answers (clearOverTokens). Was 4.
    int keepImages = 2;
    /// How long one Tick may spend running commands (milliseconds): the rest of a turn's commands run on the next
    /// ticks, so a turn with many tool calls never holds the editor's frame.
    double tickBudgetMs = 6.0;
};

/// One HTTP request and its answer, for AgentTransport.
struct AgentHttpRequest {
    std::string url;
    std::vector<std::string> headers;   ///< "Name: value" lines (the key among them: never log these)
    std::string body;
    bool stream = false;                ///< the body asks for a streamed answer (server-sent events)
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
    /// A streamed request: append the answer's bytes that arrived since the last call (true when there were any). Poll
    /// still gives the whole answer at the end. A transport that cannot stream keeps the default (nothing early).
    virtual bool PollChunk(std::string& out) { (void)out; return false; }
};
/// The real transport: okay::http::Send on a worker of okay::EngineJobs().
std::unique_ptr<AgentTransport> MakeHttpAgentTransport();

/// The API key and where it came from (OKAY_AI_API_KEY, then ANTHROPIC_API_KEY, "saved for this user"); "" when there is none.
std::string AgentApiKey(std::string* source = nullptr);
/// The per-user file the key is saved in (protected by the operating system), and saving it ("" removes it).
std::string AgentKeyFile();
bool SaveAgentKey(const std::string& key);

/// The estimated price of `model` in US dollars per million input and output tokens (list prices; 0 when unknown).
void AgentPrices(const std::string& model, double& inputPerMTok, double& outputPerMTok);

/// Steps that wait for the person before they run, for the Claude Code backend: Claude Code calls the editor's commands
/// through okay mcp and the link, so it cannot ask the panel itself; the link's McpServer asks this gate instead (only
/// for the connection the run started, named by its session tag) and holds the call as a job until the person decides.
class ApprovalGate {
public:
    struct Ask {
        int id = 0;
        std::string command;
        json::Value params;
        std::string plain;   ///< Agent::Describe
        int decision = 0;    ///< 0 waiting, 1 allowed, -1 skipped
    };
    bool active = false;     ///< a run with "Ask before changing anything" is going on
    bool askAll = true;      ///< false after "Allow all" (script.run still asks unless scriptsAllowed)
    bool scriptsAllowed = false;
    std::string tag;         ///< the session tag of the run's connection
    /// The commands the run's chat settings offer (tool mode and groups); empty = every command. The link's McpServer
    /// lists only these to the run's connection and refuses the others, so Claude Code is sent a shorter tool list.
    std::function<bool(const Command&)> offer;
    /// Whether a call of `c` from a session tagged `sessionTag` must wait for the person.
    bool Needs(const Command& c, const std::string& sessionTag) const;
    /// Whether `c` is offered to the connection tagged `sessionTag` (always, for any other connection).
    bool Offers(const Command& c, const std::string& sessionTag) const;
    int Request(const std::string& command, const json::Value& params, const std::string& plain);
    int Decision(int id) const;   ///< -2 when there is no such request
    void Decide(int id, bool allow);
    const Ask* Waiting() const;   ///< the oldest undecided one
    void Reset();                 ///< a new run: nothing waits, every earlier request counts as skipped

private:
    std::vector<Ask> m_asks;
    int m_next = 1;
};

/// A program the agent runs and reads (the Claude Code backend's `claude -p`): Start never waits, Poll appends what it
/// wrote since the last call. The editor and `okay agent` use okay's one process starter (tools/okay-cli/Process.hpp);
/// tests use a fake program.
class AgentProcess {
public:
    virtual ~AgentProcess() = default;
    virtual bool Start(const std::vector<std::string>& argv, std::string& error) = 0;
    /// Append new output; false once the program has ended and everything was read.
    virtual bool Poll(std::string& out, std::string& err) = 0;
    virtual void Stop() = 0;
    virtual int ExitCode() const = 0;
};

/// What one request sent and cost, for the token report (Agent::requestStats): the estimates are made from the request
/// body before it is sent (about 4 bytes of JSON per token; a picture by its size, width x height / 750, as the Messages
/// API documents), the usage is what the API answered.
struct AgentRequestStats {
    int request = 0;                  ///< 1, 2, ...
    long long systemTokens = 0;       ///< the system prompt
    long long toolsTokens = 0;        ///< the tool definitions Claude reads (deferred ones are not read until it searches)
    long long messagesTokens = 0;     ///< the conversation's text: the task, Claude's earlier answers, the command answers
    long long imageTokens = 0;        ///< the pictures in the conversation
    long long clearedTokens = 0;      ///< old command answers the API clears (context editing), not counted above
    int toolsSent = 0, toolsDeferred = 0, images = 0;
    chat::Usage usage;                ///< the API's own count for this request (cache reads apart)
    double seconds = 0.0;             ///< from sending the request to its whole answer
    int toolCalls = 0;                ///< tool calls in the answer
    long long EstimatedInput() const { return systemTokens + toolsTokens + messagesTokens + imageTokens; }
};

/// One thing that happened in a reply, in order (Agent::events): the chat's progress view and the tests read them.
struct AgentEvent {
    enum class Kind : std::uint8_t { Started, Request, Answer, StepStarted, StepWaiting, StepDone, StepFailed, StepSkipped, Finished };
    Kind kind = Kind::Started;
    int step = 0;              ///< the step's index (1, 2, ...) for the Step kinds, the request number for Request / Answer
    double seconds = 0.0;      ///< since the reply started
    std::string text;          ///< in plain words
};
const char* AgentEventName(AgentEvent::Kind k);

/// Where a reply is, for the chat's progress view (Agent::progress).
struct AgentProgress {
    std::vector<std::string> plan;   ///< the numbered plan from Claude's first text ("Look at the scene", ...)
    int planDone = 0;                ///< plan items finished (Claude writes "Step N:" as it reaches item N)
    int planCurrent = 0;             ///< the item it is on (1-based; 0 = none yet)
    std::string current;             ///< what is happening now, in plain words
    double fraction = -1.0;          ///< a long command's progress, 0 to 1 (-1 = not known)
    int stepsDone = 0, stepsTotal = 0;
    int requests = 0;
    double seconds = 0.0;            ///< since the reply started (to its end once it is over)
    long long tokens = 0;
    double costUsd = 0.0;
    bool onPlan = false;             ///< on the person's Claude plan: no cost to show
};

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
    int sentChars = 0;       ///< the size of the answer sent back to Claude (text, after compacting and cutting)
    int sentImages = 0;      ///< pictures sent back with it
};

class Agent {
public:
    enum class State : std::uint8_t { Idle, Thinking, WaitingApproval, Running, Done, Stopped, Failed };

    Agent(const Registry& registry, Host& host, AgentSettings settings, std::unique_ptr<AgentTransport> transport, std::string apiKey);
    /// The Claude Code backend: `process` runs `claude -p`; `gate` (may be null) holds the steps that wait for approval.
    Agent(const Registry& registry, Host& host, AgentSettings settings, std::unique_ptr<AgentProcess> process, ApprovalGate* gate);
    /// The command line the Claude Code backend runs for `task` (tests read it): print mode with stream-json output, our
    /// okay mcp as the only MCP server (--strict-mcp-config), no built-in tools (--tools ""), only our tools allowed
    /// (--allowedTools mcp__okayspace, --permission-mode dontAsk), --max-turns from the step limit, our instructions
    /// appended to its system prompt.
    /// `resume`: the Claude Code session to continue (a follow-up in the same chat; "" = a new session); `fork`: continue
    /// from it as a new session (Retry and Edit go back to the point before a message). Chat only (no tools): no MCP
    /// server at all, so no tool list is sent.
    static std::vector<std::string> ClaudeCodeArgs(const AgentSettings& s, const std::string& task, const std::string& sessionTag,
                                                   const std::string& resume = std::string(), bool fork = false);
    /// Claude Code's tool name for a command ("mcp__okayspace__object_create").
    static std::string ClaudeCodeToolName(const std::string& command);
    bool onPlan() const { return m_settings.backend == AgentBackend::ClaudeCode; }
    ~Agent();
    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;

    /// Begin a run. False (with error()) when one is running, the task is empty or there is no key.
    bool Start(const std::string& task);
    /// A follow-up message in the same chat: the API key path sends the history so far with it; Claude Code resumes its
    /// session. Steps, the log and the token counts start again for this reply.
    bool Continue(const std::string& text);
    /// The API key path: the conversation to continue from (a reopened chat's text turns, or the history as it was before
    /// a message, for Retry and Edit). Claude Code: the session to resume next, and whether to fork it.
    void SetHistory(json::Value messages) { m_messages = std::move(messages); }
    const json::Value& history() const { return m_messages; }
    void SetResume(const std::string& sessionId, bool fork) { m_resume = sessionId; m_fork = fork; }
    /// Claude Code: the session id it reported (system init / result); "" before it said.
    const std::string& sessionId() const { return m_sessionId; }
    /// The reply so far: every text block of this turn, and the text still streaming in.
    std::string replyText() const;
    /// The tokens this turn used, by kind (cache reads apart).
    chat::Usage usage() const;
    /// "Allow all" was chosen in this run (the chat remembers it for its next messages).
    bool allowedAll() const { return onPlan() ? (m_gate && m_gate->active && !m_gate->askAll) : (m_settings.askFirst && !m_askAlways); }
    /// Bumped whenever replyText() or the steps change (the window redraws the reply only then).
    std::uint64_t revision() const { return m_revision; }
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
    /// One row per request of this reply: what it sent (estimated) and what the API counted.
    const std::vector<AgentRequestStats>& requestStats() const { return m_stats; }
    /// The token use of this reply in plain words, a few lines: per kind (instructions, tool list, conversation,
    /// pictures), cache reads and writes, the biggest command answers, the cost. For the chat's usage line tooltip and
    /// `okay agent`.
    std::string TokenReport() const;
    /// Estimate what `body` (a Messages API request) makes Claude read: with context editing in the body, the answers
    /// the API would clear (its documented rule: over the trigger, everything but the newest kept calls, when that is at
    /// least clear_at_least) are counted as cleared.
    static AgentRequestStats EstimateRequest(const json::Value& body);
    /// The events of this reply so far, oldest first.
    const std::vector<AgentEvent>& events() const { return m_events; }
    /// Where the reply is now.
    AgentProgress progress() const;
    /// The numbered items of a plan ("1. Look\n2) Build" -> {"Look", "Build"}); empty when the text has fewer than two.
    static std::vector<std::string> PlanItems(const std::string& text);
    /// The highest "Step N" a text names at the start of a line (0 = none).
    static int StepMarker(const std::string& text);
    /// A command's answer as it is sent to Claude: compacted (see AgentSettings::compactResults) when `compact`, then cut
    /// to `maxChars`. `seen` holds the long texts already sent in this reply (a repeat becomes a short note).
    static std::string ResultText(const Result& r, bool compact, std::size_t maxChars, int maxItems, std::vector<std::size_t>* seen);
    /// Whether `model` takes the API's context editing (clear_tool_uses; not the Claude 3 models).
    static bool ContextEditingForModel(const std::string& model);
    static constexpr const char* kContextEditingBeta = "context-management-2025-06-27";
    /// Take every thinking block out of `messages` (allowed after an edit: none of them is then replayed); a message
    /// left empty gets a short note. Returns how many were taken out.
    static int StripThinking(json::Value& messages);
    int undoSteps() const { return m_undoSteps; }
    const AgentSettings& settings() const { return m_settings; }
    AgentSettings& settings() { return m_settings; }

    /// The request body the next call sends (tests read it): model, max_tokens, system, tools, messages.
    json::Value RequestBody() const;
    /// The commands offered as tools: every command but the aliases and the per-menu-item ops (op.list / op.run reach
    /// those), as Messages API tools {name, description, input_schema}.
    static json::Value ToolsJson(const Registry& registry);
    /// The Messages API's tool search tool (a server tool, never deferred): with it, the other tools are sent with
    /// "defer_loading": true and Claude loads only the ones it searches for.
    static constexpr const char* kToolSearchType = "tool_search_tool_bm25_20251119";
    static constexpr const char* kToolSearchName = "tool_search_tool_bm25";
    /// The effort sent for `model`: "" (not sent) on models that refuse effort (Claude Sonnet 4.5, Haiku 4.5 and older),
    /// a level the model has in place of one it lacks (xhigh is high on the 4.6 models), else `effort` as it is.
    static std::string EffortForModel(const std::string& model, const std::string& effort);
    /// Whether `model` has the tool search tool (Opus 4.1 and older do not: the tools are then sent all loaded).
    static bool ToolSearchForModel(const std::string& model);
    /// The note an old command answer is replaced with.
    static constexpr const char* kRemovedResult = "(old result removed to save tokens)";
    /// About how many tokens `messages` is (its JSON bytes / 4).
    static long long EstimateTokens(const json::Value& messages);
    /// If `messages` is over `overTokens`, replace the content of every tool_result older than the last `keep` tool
    /// calls with kRemovedResult and take out every thinking block (Claude's earlier reasoning is tied to the history it
    /// saw, so an edited history must not replay it). Returns whether anything changed. Done once, when a follow-up
    /// starts, never in the middle of a reply's tool calls.
    static bool TrimOldResults(json::Value& messages, long long overTokens, int keep);
    /// The note an old picture is replaced with.
    static constexpr const char* kRemovedImage = "(earlier picture removed to save tokens; take a new screenshot to look again)";
    /// If `messages` holds more than 2 * `keep` pictures (image blocks inside tool results), replace all but the newest
    /// `keep` with kRemovedImage. Returns how many were replaced.
    static int DropOldImages(json::Value& messages, int keep);
    /// The system prompt for these settings: the short prompt, the world notes when tools are offered, the chat's own
    /// instructions.
    static std::string SystemPrompt(const AgentSettings& s);
    /// `s` cut to `n` bytes (never inside a UTF-8 character), with a note saying how much was cut.
    static std::string CutResult(const std::string& s, std::size_t n);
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
    void TickClaudeCode();
    void TakeClaudeCodeEvent(const json::Value& ev);
    void FinishClaudeCode();
    bool Begin(const std::string& text, bool followUp);
    void TakeStreamBytes(const std::string& bytes);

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
    // The Claude Code backend.
    std::unique_ptr<AgentProcess> m_process;
    ApprovalGate* m_gate = nullptr;
    std::string m_outBuf, m_errBuf, m_tag;
    bool m_gotResult = false;
    // Chat: the text of this turn, the stream being read, Claude Code's session and its token counts.
    std::string m_turnText;
    chat::SseParser m_sse;
    chat::StreamAssembler m_stream;
    std::size_t m_streamFed = 0;
    std::string m_sessionId, m_resume;
    bool m_fork = false;
    chat::UsageTally m_tally;
    chat::Usage m_usage;
    std::uint64_t m_revision = 0;
    std::vector<AgentRequestStats> m_stats;
    std::chrono::steady_clock::time_point m_sentAt{}, m_startedAt{}, m_endedAt{};
    std::vector<AgentEvent> m_events;
    std::vector<std::size_t> m_seenTexts;   ///< hashes of the long texts already sent in this reply
    int m_planMarker = 0;                   ///< the highest "Step N" Claude wrote
    void Event(AgentEvent::Kind k, int step, const std::string& text);
};

} // namespace okay::automation
