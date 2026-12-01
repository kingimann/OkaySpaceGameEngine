#pragma once
// Automation over the Model Context Protocol: the automation command table (Automation.hpp) served as MCP tools, so an
// AI agent (or any MCP client) can list and run every command. Transport-free: Handle() takes one JSON-RPC message and
// gives the answer; ServeStdio() is the stdio transport (one message per line, as MCP's stdio transport says), which
// `okay mcp` runs. The running editor answers the same messages on its local automation link (editor/AutomationEditor).
//
// Long commands (build.run, a long play.step, bakes) go on as jobs (Automation.hpp: JobTable): tools/call is then answered
// when the job ends, and Pump() runs the jobs' slices and sends what is due: notifications/progress for a request that
// gave a progressToken, the deferred answers; notifications/cancelled stops the job (and its answer is not sent, as the
// spec says). Resources (the open scene's hierarchy, the project's files, the Console log, the command reference) and
// prompts (build a level from a description, fix the scene's problems, ...) are offered too.
//
// Written from the public specifications only: JSON-RPC 2.0 (request, notification, response, error object, batch) and
// the Model Context Protocol (lifecycle: initialize / notifications/initialized / ping; tools: tools/list, tools/call with
// text, image and structured content, isError for a tool's own failure; utilities: progress, cancellation; resources:
// resources/list, resources/read, resources/templates/list; prompts: prompts/list, prompts/get). No MCP SDK and no JSON-RPC library: the JSON is
// okay::json.
#include "okay/Automation/Automation.hpp"

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace okay::automation {

class ApprovalGate;   // Agent.hpp

struct McpOptions {
    std::string serverName = "okay-engine";
    std::string serverVersion;   ///< the engine version ("" = "dev")
    std::string instructions;    ///< shown to the agent at initialize ("" = a short default)
};

class McpServer {
public:
    McpServer(const Registry& registry, Host& host, McpOptions options = {});

    /// One JSON-RPC message (a request, a notification or a batch). Returns the answer as one line of JSON text, or ""
    /// when nothing is to be answered now (a notification, or a tools/call that went on as a job: Pump answers it). Never
    /// throws.
    std::string Handle(const std::string& message);
    /// Run the jobs' slices for about `budgetMs` and return the messages that are due, one line each: progress
    /// notifications and the answers of tools/call requests whose job ended. Call it between messages (and once a frame
    /// in the editor) while Busy().
    std::vector<std::string> Pump(double budgetMs = 8.0);
    /// tools/call requests that wait for their job.
    bool Busy() const { return !m_pending.empty(); }
    /// Ask `gate` before a changing command from this connection runs, when the gate's run is the one this connection
    /// belongs to (its session tag, sent by `okay mcp --session-tag` as the notification notifications/okay/session).
    /// The call then waits as a job until the person decides. Null: never ask (the default).
    void SetApprovalGate(ApprovalGate* gate) { m_gate = gate; }
    const std::string& SessionTag() const { return m_sessionTag; }

    /// True once the client sent initialize.
    bool Initialized() const { return m_initialized; }
    /// The protocol version agreed at initialize.
    const std::string& ProtocolVersion() const { return m_version; }

    /// The MCP tool name of a command: "scene.create_object" -> "scene_create_object" (tool names are kept to letters,
    /// digits, '_' and '-', which every MCP client accepts). Registry::Add refuses a name whose tool name another command
    /// already has, so the mapping is one to one.
    static std::string ToolName(const std::string& command);
    /// The command a tool name stands for (null when none).
    const Command* FindTool(const std::string& tool) const;

    /// The protocol versions this server speaks, newest first.
    static const char* const* SupportedVersions(int* count);

private:
    json::Value HandleOne(const json::Value& msg, bool& reply, bool inBatch);
    json::Value ToolsList() const;
    json::Value ToolsCall(const json::Value& params, std::string& rpcError, int& rpcCode, Result* deferred, bool background) const;
    json::Value ResourcesList() const;
    json::Value ResourcesRead(const json::Value& params, std::string& rpcError, int& rpcCode) const;
    json::Value PromptsList() const;
    json::Value PromptsGet(const json::Value& params, std::string& rpcError, int& rpcCode) const;

    struct Pending {
        json::Value id;            ///< the tools/call request's id
        std::string job;
        json::Value token;         ///< its progressToken (null = none)
        std::uint64_t sent = 0;    ///< the job's `changes` when the last notification went out
        double lastProgress = -1;
    };
    const Registry& m_registry;
    Host& m_host;
    McpOptions m_opt;
    bool m_initialized = false;
    std::string m_version;
    std::vector<Pending> m_pending;
    ApprovalGate* m_gate = nullptr;
    std::string m_sessionTag;
};

/// The tool result MCP sends for a command's Result: its JSON as text and as structuredContent, images as image content,
/// isError for the command's own failure. The in-editor AI agent reads results in the same shape.
json::Value ToolResultJson(const Result& r);

/// Serve `server` one line at a time. `readLine(line, waitMs)` gives the next message line: 1 = a line, 0 = none within
/// `waitMs` yet, -1 = the input ended. While jobs run, the loop asks with a short wait and runs the jobs' slices (their
/// progress written as it comes) in between, so a cancellation is read while a job runs. Each answer is one line on
/// `out` (flushed); lines that are only white space are skipped. At the end of the input the running jobs finish and
/// their answers are written. Returns 0.
int ServeLines(McpServer& server, const std::function<int(std::string& line, int waitMs)>& readLine, std::ostream& out);
/// The same over a stream (tests, files): every line is there at once, so each job runs to its end before the next line.
int ServeStdio(McpServer& server, std::istream& in, std::ostream& out);

} // namespace okay::automation
