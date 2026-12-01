// The AI agent (okay/Automation/Agent.hpp): a Messages API tool-use loop over the automation command table. Written from
// the Anthropic Messages API's public documentation (POST /v1/messages; x-api-key and anthropic-version headers; tools
// with name, description and input_schema; tool_use and tool_result blocks; stop_reason; usage) and the engine's own
// HTTP seam (okay/Platform/NativeFetch.hpp). Our own code; no SDK.
#include "okay/Automation/Agent.hpp"

#include "okay/Automation/Mcp.hpp"                  // McpServer::ToolName: the same tool names MCP agents see
#include "okay/Core/Jobs.hpp"                       // EngineJobs: the request runs on a worker
#include "okay/Core/Paths.hpp"
#include "okay/Platform/Account/AccountDetail.hpp"  // ReadSecretFile / WriteSecretFile: the key, protected per user
#include "okay/Platform/NativeFetch.hpp"            // okay::http::Send: WinHTTP / our own HTTP client

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace okay::automation {

namespace {

const char* const kSystemPrompt =
    "You are the AI agent inside the OkaySpace game editor. The person gives you a task about the project and scene that "
    "are open; you do it with the tools, which are the editor's automation commands (each tool name is a command name with "
    "'.' written as '_').\n"
    "How to work:\n"
    "1. Begin your first answer with a short numbered plan (3 to 8 lines, plain words), then start.\n"
    "2. Look before you change: scene_hierarchy, scene_find, object_inspect. Objects are named by id (a GUID), a path such "
    "as Parent/Child, or a unique name.\n"
    "3. Prefer the specific commands (object_create, transform_set, component_set, material_assign, terrain_stroke ...). "
    "op_list and op_run reach every menu item. automation_describe explains any command.\n"
    "4. Every change is one undo step; the person can undo your whole run. Do not save the scene unless the task says so.\n"
    "5. Check your work (scene_validate, viewport_screenshot) and fix what is wrong.\n"
    "6. A command that fails tells you why: correct the call and go on; do not repeat a call that failed the same way.\n"
    "7. Some steps wait for the person's approval; a step they refuse comes back as an error: respect it.\n"
    "8. Finish with a short summary of what you did and anything left undone. Do not ask the person questions; when the "
    "task is unclear, make a sensible choice and say which.";

std::string Cut(const std::string& s, std::size_t n) {
    if (s.size() <= n) return s;
    return s.substr(0, n) + "... (cut: " + std::to_string(s.size() - n) + " more characters)";
}

bool UsesServerFallbacks(const std::string& model) {
    // The models the Messages API's server-side refusal fallback ("fallbacks": "default") is documented for.
    for (const char* m : {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5"})
        if (model == m) return true;
    return false;
}

// ---- The real transport --------------------------------------------------------------------------------------------

class HttpTransport : public AgentTransport {
public:
    ~HttpTransport() override { Abort(); }
    void Start(const AgentHttpRequest& request) override {
        auto s = std::make_shared<Shared>();
        m_s = s;
        AgentHttpRequest req = request;
        okay::EngineJobs().Submit([s, req] {
            const okay::http::Result r = okay::http::Send("POST", req.url, req.headers, req.body, std::string(), 10 * 60 * 1000);
            s->out.reached = r.reached;
            s->out.status = r.status;
            s->out.body = r.body;
            s->out.error = r.error;
            s->done.store(true);
        }, okay::JobOptions{okay::JobPriority::Normal, "AI agent request"});
    }
    bool Poll(AgentHttpResponse& out) override {
        if (!m_s || !m_s->done.load()) return false;
        out = m_s->out;
        m_s.reset();
        return true;
    }
    void Abort() override { m_s.reset(); }   // the worker finishes on its own; its answer is dropped with the state

private:
    struct Shared {
        std::atomic<bool> done{false};
        AgentHttpResponse out;
    };
    std::shared_ptr<Shared> m_s;
};

} // namespace

std::unique_ptr<AgentTransport> MakeHttpAgentTransport() { return std::make_unique<HttpTransport>(); }

std::string DefaultAgentEndpoint() {
    if (const char* b = std::getenv("ANTHROPIC_BASE_URL")) {
        std::string base = b;
        while (!base.empty() && base.back() == '/') base.pop_back();
        if (!base.empty()) return base + "/v1/messages";
    }
    return kAnthropicMessagesUrl;
}

std::string AgentKeyFile() { return Paths::Join(Paths::Join(Paths::ConfigDir(), "automation"), "anthropic_key.txt"); }

std::string AgentApiKey(std::string* source) {
    if (const char* e = std::getenv("ANTHROPIC_API_KEY")) {
        if (*e) { if (source) *source = "the ANTHROPIC_API_KEY environment variable"; return e; }
    }
    std::string key;
    if (account::detail::ReadSecretFile(std::filesystem::u8path(AgentKeyFile()), key) && !key.empty()) {
        while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' ')) key.pop_back();
        if (source) *source = "the key saved for this user";
        return key;
    }
    if (source) source->clear();
    return {};
}

bool SaveAgentKey(const std::string& key) {
    const std::filesystem::path p = std::filesystem::u8path(AgentKeyFile());
    std::error_code ec;
    if (key.empty()) { std::filesystem::remove(p, ec); return !std::filesystem::exists(p, ec); }
    std::filesystem::create_directories(p.parent_path(), ec);
    return account::detail::WriteSecretFile(p, key);
}

void AgentPrices(const std::string& model, double& in, double& out) {
    struct P { const char* model; double in, out; };
    // List prices per million tokens (Anthropic's published table as of 2026-11).
    static const P kPrices[] = {
        {"claude-fable-5-2", 8, 40}, {"claude-fable-5-1", 10, 50}, {"claude-fable-5", 10, 50}, {"claude-opus-5-5", 4, 20},
        {"claude-opus-5", 5, 25}, {"claude-opus-4-8", 5, 25}, {"claude-opus-4-7", 5, 25}, {"claude-opus-4-6", 5, 25},
        {"claude-sonnet-5-5", 2, 10}, {"claude-sonnet-5", 2, 10}, {"claude-sonnet-4-6", 3, 15}, {"claude-haiku-5-5", 0.10, 0.50},
        {"claude-haiku-4-5", 1, 5},
    };
    in = out = 0.0;
    for (const P& p : kPrices) if (model == p.model) { in = p.in; out = p.out; return; }
}

// ---- Agent ---------------------------------------------------------------------------------------------------------

namespace {

std::string Num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::fabs(v) < 1e-9 ? 0.0 : v);
    return b;
}

/// A parameter value in plain words: text in quotes, numbers as they are, {x,y,z} as "x, y, z", lists joined.
std::string PlainValue(const json::Value& v) {
    if (v.IsString()) return "\"" + Cut(v.string, 80) + "\"";
    if (v.IsNumber()) return Num(v.number);
    if (v.IsBool()) return v.boolean ? "yes" : "no";
    if (v.IsObject()) {
        const json::Value* x = v.Get("x");
        const json::Value* y = v.Get("y");
        const json::Value* z = v.Get("z");
        if (x && y && x->IsNumber() && y->IsNumber()) return Num(x->number) + ", " + Num(y->number) + (z && z->IsNumber() ? ", " + Num(z->number) : std::string());
    }
    if (v.IsArray()) {
        std::string out;
        for (std::size_t i = 0; i < v.array.size() && i < 6; ++i) out += (i ? ", " : "") + PlainValue(v.array[i]);
        if (v.array.size() > 6) out += ", ...";
        return out;
    }
    return Cut(json::Write(v), 80);
}

std::string Str(const json::Value& p, const char* k) {
    const json::Value* v = p.IsObject() ? p.Get(k) : nullptr;
    return v && !v->IsNull() ? PlainValue(*v) : std::string();
}

} // namespace

std::string Agent::Describe(const Registry& registry, const std::string& command, const json::Value& params) {
    const json::Value& p = params;
    auto has = [&](const char* k) { return !Str(p, k).empty(); };
    std::string s;
    if (command == "object.create") {
        const json::Value* kind = p.IsObject() ? p.Get("kind") : nullptr;
        const std::string k = kind && kind->IsString() ? kind->string : "empty";
        s = std::string("Create ") + (k == "empty" ? "an empty object" : (std::string(k[0] == 'e' ? "an " : "a ") + k));
        if (has("name")) s += " called " + Str(p, "name");
        if (has("parent")) s += " under " + Str(p, "parent");
        if (has("position")) s += " at " + Str(p, "position");
        return s;
    }
    if (command == "transform.set") {
        s = "Move " + Str(p, "object");
        std::vector<std::string> parts;
        if (has("position")) parts.push_back("to " + Str(p, "position"));
        if (has("rotation")) parts.push_back("turned " + Str(p, "rotation") + " degrees");
        if (has("scale")) parts.push_back("sized " + Str(p, "scale"));
        if (parts.empty()) return "Change " + Str(p, "object") + "'s position, rotation and size";
        s = (has("position") ? "Move " : "Change ") + Str(p, "object");
        for (std::size_t i = 0; i < parts.size(); ++i) s += (i ? ", " : " ") + parts[i];
        return s;
    }
    if (command == "object.delete") return "Delete " + Str(p, "objects") + Str(p, "object");
    if (command == "object.rename") return "Rename " + Str(p, "object") + " to " + Str(p, "name");
    if (command == "object.reparent") return "Put " + Str(p, "object") + (has("parent") ? " under " + Str(p, "parent") : std::string(" at the top of the scene"));
    if (command == "object.duplicate") return "Duplicate " + Str(p, "object");
    if (command == "component.add") return "Add a " + Str(p, "type") + " to " + Str(p, "object");
    if (command == "component.set") return "Set " + Str(p, "path") + " of " + Str(p, "object") + " to " + Str(p, "value");
    if (command == "material.assign") return "Give " + Str(p, "objects") + " the material " + Str(p, "path");
    if (command == "material.create") return "Make the material " + Str(p, "path");
    if (command == "undo.undo") return "Undo " + (has("steps") ? Str(p, "steps") + " steps" : std::string("the last step"));
    if (command == "scene.save") return "Save the scene" + (has("path") ? " as " + Str(p, "path") : std::string());
    if (command == "play.step") return "Run the game for " + (has("frames") ? Str(p, "frames") : std::string("1")) + " frames";
    if (command == "script.run") return "Run a " + (has("language") ? Str(p, "language") : std::string("script")) + " script in the editor";
    // Any other command: its own summary (the first sentence), then its parameters.
    const Command* c = registry.Find(command);
    s = c ? c->summary : command;
    const std::size_t stop = s.find(". ");
    if (stop != std::string::npos) s = s.substr(0, stop);
    if (s.size() > 1 && s.back() == '.') s.pop_back();
    if (s.size() > 120) s = s.substr(0, 117) + "...";
    std::string args;
    if (p.IsObject()) for (const auto& kv : p.object) {
        if (kv.second.IsNull()) continue;
        args += (args.empty() ? "" : "; ") + kv.first + ": " + PlainValue(kv.second);
    }
    return args.empty() ? s : s + " (" + Cut(args, 200) + ")";
}

const char* Agent::StateName(State s) {
    switch (s) {
    case State::Idle: return "Idle";
    case State::Thinking: return "Thinking...";
    case State::WaitingApproval: return "Waiting for your approval";
    case State::Running: return "Working";
    case State::Done: return "Done";
    case State::Stopped: return "Stopped";
    case State::Failed: return "Failed";
    }
    return "idle";
}

Agent::Agent(const Registry& registry, Host& host, AgentSettings settings, std::unique_ptr<AgentTransport> transport, std::string apiKey)
    : m_registry(registry), m_host(host), m_settings(std::move(settings)), m_transport(std::move(transport)), m_key(std::move(apiKey)) {}

Agent::~Agent() {
    if (m_transport && m_inFlight) m_transport->Abort();
}

json::Value Agent::ToolsJson(const Registry& registry) {
    json::Value tools = json::Value::Arr();
    for (const Command* c : registry.List()) {
        if (!c->aliasOf.empty()) continue;
        if (c->name.rfind("op.", 0) == 0 && c->name != "op.list" && c->name != "op.run") continue;   // op.run reaches each one
        std::string desc = c->summary;
        if (!c->result.empty()) desc += " Returns " + c->result + ".";
        if (c->flags & flag::Undoable) desc += " One undo step.";
        if (c->flags & flag::NeedsPlay) desc += " Only while playing.";
        tools.Push(json::Value::Obj().Set("name", json::Value::Str(McpServer::ToolName(c->name))).Set("description", json::Value::Str(desc))
                       .Set("input_schema", Registry::InputSchema(*c)));
    }
    return tools;
}

json::Value Agent::RequestBody() const {
    json::Value body = json::Value::Obj();
    body.Set("model", json::Value::Str(m_settings.model));
    body.Set("max_tokens", json::Value::Num(m_settings.maxOutputTokens));
    body.Set("system", json::Value::Str(kSystemPrompt));
    body.Set("tools", ToolsJson(m_registry));
    body.Set("messages", m_messages);
    body.Set("cache_control", json::Value::Obj().Set("type", json::Value::Str("ephemeral")));   // the tools and history are re-sent each turn
    if (UsesServerFallbacks(m_settings.model)) body.Set("fallbacks", json::Value::Str("default"));
    return body;
}

void Agent::Note(const std::string& line) { m_log.push_back(line); }

double Agent::costUsd() const {
    double in = 0, out = 0;
    AgentPrices(m_settings.model, in, out);
    if (in == 0.0 && out == 0.0) AgentPrices(kDefaultAgentModel, in, out);   // an unknown model is estimated at the default's price
    return (double)m_inTokens / 1e6 * in + (double)m_outTokens / 1e6 * out;
}

bool Agent::OverLimit(std::string& why) const {
    int ran = 0;
    for (const AgentStep& s : m_steps) if (s.state == AgentStep::State::Done || s.state == AgentStep::State::Failed) ++ran;
    if (ran >= m_settings.maxSteps) { why = "The step limit (" + std::to_string(m_settings.maxSteps) + " commands) was reached."; return true; }
    if (m_settings.maxTokens > 0 && tokensUsed() >= m_settings.maxTokens) { why = "The token limit (" + std::to_string(m_settings.maxTokens) + ") was reached."; return true; }
    if (m_settings.maxCostUsd > 0 && costUsd() >= m_settings.maxCostUsd) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.2f", m_settings.maxCostUsd);
        why = std::string("The cost limit ($") + buf + ") was reached.";
        return true;
    }
    return false;
}

bool Agent::Start(const std::string& task) {
    if (Running()) { m_error = "A run is going on; stop it first."; return false; }
    std::string t = task;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
    if (t.empty()) { m_error = "Type what the agent should do."; return false; }
    if (m_key.empty()) { m_error = "No API key: set ANTHROPIC_API_KEY or save a key for this user."; return false; }
    if (!m_transport) { m_error = "This build has no way to reach the API."; return false; }
    m_task = t;
    m_plan.clear(); m_final.clear(); m_error.clear();
    m_steps.clear(); m_log.clear(); m_queue.clear();
    m_inTokens = m_outTokens = 0;
    m_requests = 0;
    m_undoSteps = 0;
    m_undoAtStart = m_host.UndoCount();
    m_askAlways = m_settings.askFirst;
    m_pendingResults = json::Value::Arr();
    m_messages = json::Value::Arr();
    m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", json::Value::Str(m_task)));
    Note("Task: " + m_task);
    SendRequest();
    return true;
}

void Agent::SendRequest() {
    std::string why;
    if (OverLimit(why)) { Finish(State::Stopped, why); return; }
    AgentHttpRequest req;
    req.url = m_settings.endpoint;
    req.headers = {"content-type: application/json", "anthropic-version: 2023-06-01", "x-api-key: " + m_key};
    if (UsesServerFallbacks(m_settings.model)) req.headers.push_back("anthropic-beta: server-side-fallback-2026-07-01");
    req.body = json::Write(RequestBody());
    ++m_requests;
    m_state = State::Thinking;
    m_inFlight = true;
    Note("Asking " + m_settings.model + " (request " + std::to_string(m_requests) + ")...");
    m_transport->Start(req);
}

void Agent::Tick() {
    if (m_state == State::Thinking && m_inFlight) {
        AgentHttpResponse r;
        if (m_transport->Poll(r)) { m_inFlight = false; TakeResponse(r); }
        return;
    }
    if (m_state == State::Running && !m_queue.empty()) {
        AgentStep& s = m_steps[m_queue.front()];
        if (s.job.empty()) return;
        if (m_host.jobs().Running() > 0) m_host.jobs().Pump(m_host, 8.0);
        const JobInfo* j = m_host.jobs().Find(s.job);
        if (!j) { FinishTool(s, Result::Fail(code::Internal, "The job was lost.")); return; }
        if (j->state == JobInfo::State::Running) return;
        FinishTool(s, j->result);
    }
}

void Agent::TakeResponse(const AgentHttpResponse& r) {
    if (!r.reached) { Finish(State::Failed, "The Anthropic API could not be reached: " + (r.error.empty() ? std::string("no answer") : r.error)); return; }
    json::Value v;
    std::string why;
    const bool parsed = json::Parse(r.body, v, &why);
    if (r.status != 200) {
        std::string msg;
        if (parsed) if (const json::Value* e = v.Get("error")) if (const json::Value* m = e->Get("message")) if (m->IsString()) msg = m->string;
        std::string hint;
        if (r.status == 401) hint = " (the API key was refused: check it)";
        else if (r.status == 429 || r.status == 529) hint = " (the service is busy or the account's rate limit was reached: try again in a minute)";
        Finish(State::Failed, "The Anthropic API answered " + std::to_string(r.status) + hint + (msg.empty() ? std::string(".") : ": " + msg));
        return;
    }
    if (!parsed) { Finish(State::Failed, "The API's answer is not JSON: " + why); return; }
    if (const json::Value* u = v.Get("usage")) {
        auto n = [&](const char* k) { const json::Value* x = u->Get(k); return x && x->IsNumber() ? (long long)x->number : 0LL; };
        // Cached input is counted as input (the limit is about what the run handles); the cost estimate uses list prices.
        m_inTokens += n("input_tokens") + n("cache_creation_input_tokens") + n("cache_read_input_tokens");
        m_outTokens += n("output_tokens");
    }
    const json::Value* content = v.Get("content");
    const json::Value* stop = v.Get("stop_reason");
    const std::string stopReason = stop && stop->IsString() ? stop->string : std::string();
    if (stopReason == "refusal") { Finish(State::Failed, "The model declined this task."); return; }
    if (!content || !content->IsArray()) { Finish(State::Failed, "The API's answer has no content."); return; }
    // The assistant's turn goes back into the conversation unchanged (thinking blocks included, as the API asks).
    m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("assistant")).Set("content", *content));
    m_queue.clear();
    m_pendingResults = json::Value::Arr();
    for (const json::Value& b : content->array) {
        const json::Value* type = b.Get("type");
        if (!type || !type->IsString()) continue;
        if (type->string == "text") {
            const json::Value* t = b.Get("text");
            if (!t || !t->IsString() || t->string.empty()) continue;
            if (m_plan.empty()) m_plan = t->string;
            m_final = t->string;
            Note("Claude: " + Cut(t->string, 2000));
        } else if (type->string == "tool_use") {
            AgentStep s;
            s.index = (int)m_steps.size() + 1;
            if (const json::Value* id = b.Get("id")) if (id->IsString()) s.toolUseId = id->string;
            std::string tool;
            if (const json::Value* n = b.Get("name")) if (n->IsString()) tool = n->string;
            s.command = tool;
            for (const Command* c : m_registry.List()) if (McpServer::ToolName(c->name) == tool) { s.command = c->name; break; }
            if (const json::Value* in = b.Get("input")) s.params = *in;
            s.state = AgentStep::State::Running;
            s.plain = Describe(m_registry, s.command, s.params);
            m_steps.push_back(std::move(s));
            m_queue.push_back(m_steps.size() - 1);
        }
    }
    if (m_queue.empty()) {
        if (stopReason == "pause_turn") { SendRequest(); return; }
        if (stopReason == "max_tokens") Note("The answer reached its length limit.");
        Finish(State::Done, std::string());
        return;
    }
    m_state = State::Running;
    RunNextTool();
}

const AgentStep* Agent::WaitingStep() const {
    if (m_state != State::WaitingApproval || m_queue.empty()) return nullptr;
    return &m_steps[m_queue.front()];
}

void Agent::RunNextTool() {
    while (!m_queue.empty() && m_state == State::Running) {
        AgentStep& s = m_steps[m_queue.front()];
        std::string why;
        if (OverLimit(why)) { Finish(State::Stopped, why); return; }
        const Command* c = m_registry.Find(s.command);
        if (!c) { FinishTool(s, Result::Fail(code::UnknownCommand, "There is no tool called " + s.command + ".")); continue; }
        s.changes = (c->flags & flag::Mutates) != 0;
        const bool script = (c->aliasOf.empty() ? c->name : c->aliasOf) == "script.run";
        if ((script && !m_settings.allowScripts) || (s.changes && m_askAlways)) {
            s.state = AgentStep::State::WaitingApproval;
            m_state = State::WaitingApproval;
            Note("Step " + std::to_string(s.index) + " waits for your approval: " + s.plain);
            return;
        }
        s.state = AgentStep::State::Running;
        s.undoSteps = m_host.UndoCount();   // the count before; FinishTool turns it into the steps this command made
        RunOptions ro;
        ro.background = true;   // a long command goes on as a job; Tick follows it
        Result r = m_registry.Run(m_host, s.command, s.params, ro);
        if (!r.job.empty()) {
            s.job = r.job;
            Note("Step " + std::to_string(s.index) + ": " + s.plain + " (running...)");
            return;   // Tick finishes it
        }
        FinishTool(s, std::move(r));
        return;   // FinishTool goes on to the next one
    }
}

void Agent::FinishTool(AgentStep& s, Result r) {
    const int before = s.undoSteps;
    const int after = m_host.UndoCount();
    s.undoSteps = before >= 0 && after > before ? after - before : 0;
    m_undoSteps += s.undoSteps;
    s.job.clear();
    s.state = r.ok ? AgentStep::State::Done : AgentStep::State::Failed;
    s.summary = s.plain + (r.ok ? " - done" : " - did not work: " + r.error.message);
    Note("Step " + std::to_string(s.index) + ": " + s.summary);
    // The tool_result: the command's answer as JSON text (cut to a size), and the pictures it made.
    json::Value blocks = json::Value::Arr();
    blocks.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(Cut(json::Write(r.ToJson()), (std::size_t)m_settings.resultChars))));
    for (const Attachment& a : r.attachments)
        blocks.Push(json::Value::Obj().Set("type", json::Value::Str("image"))
                        .Set("source", json::Value::Obj().Set("type", json::Value::Str("base64")).Set("media_type", json::Value::Str(a.mimeType)).Set("data", json::Value::Str(a.base64))));
    json::Value tr = json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str(s.toolUseId)).Set("content", std::move(blocks));
    if (!r.ok) tr.Set("is_error", json::Value::Boolean(true));
    m_pendingResults.Push(std::move(tr));
    s.result = std::move(r);
    if (!m_queue.empty()) m_queue.erase(m_queue.begin());
    if (m_state != State::Running && m_state != State::WaitingApproval) return;   // stopped meanwhile
    m_state = State::Running;
    if (!m_queue.empty()) { RunNextTool(); return; }
    // Every tool_use of the turn has its result: all of them go back in one user message.
    m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", m_pendingResults));
    m_pendingResults = json::Value::Arr();
    SendRequest();
}

void Agent::Approve(bool yes, bool always) {
    if (m_state != State::WaitingApproval || m_queue.empty()) return;
    AgentStep& s = m_steps[m_queue.front()];
    m_state = State::Running;
    if (!yes) {
        s.undoSteps = m_host.UndoCount();
        FinishTool(s, Result::Fail(code::Refused, "The person did not allow this step."));
        if (s.state == AgentStep::State::Failed) s.state = AgentStep::State::Skipped;
        return;
    }
    if (always) m_askAlways = false;
    const Command* c = m_registry.Find(s.command);
    s.undoSteps = m_host.UndoCount();
    RunOptions ro;
    ro.background = true;
    Result r = m_registry.Run(m_host, s.command, s.params, ro);
    (void)c;
    if (!r.job.empty()) { s.job = r.job; s.state = AgentStep::State::Running; Note("Step " + std::to_string(s.index) + ": " + s.plain + " (running...)"); return; }
    FinishTool(s, std::move(r));
}

void Agent::Stop() {
    if (!Running()) return;
    if (m_inFlight) { m_transport->Abort(); m_inFlight = false; }
    for (std::size_t i : m_queue) {
        AgentStep& s = m_steps[i];
        if (!s.job.empty()) { m_host.jobs().Cancel(s.job); s.job.clear(); }
        if (s.state == AgentStep::State::WaitingApproval || s.state == AgentStep::State::Running) s.state = AgentStep::State::Skipped;
    }
    m_queue.clear();
    Finish(State::Stopped, "Stopped by the person.");
}

void Agent::Finish(State s, const std::string& why) {
    if (m_inFlight) { m_transport->Abort(); m_inFlight = false; }
    m_state = s;
    if (s == State::Failed) m_error = why;
    else if (!why.empty()) m_error = why;
    char cost[32];
    std::snprintf(cost, sizeof cost, "%.3f", costUsd());
    Note(std::string(s == State::Done ? "Done" : s == State::Stopped ? "Stopped" : "Failed") + (why.empty() ? std::string() : ": " + why) +
         " (" + std::to_string(tokensUsed()) + " tokens, about $" + cost + ", " + std::to_string(m_undoSteps) + " undo steps)");
}

bool Agent::UndoRun() {
    if (Running()) { m_error = "Stop the run first."; return false; }
    if (m_undoSteps <= 0) { m_error = "This run changed nothing that Undo can take back."; return false; }
    if (m_undoAtStart >= 0 && m_host.UndoCount() != m_undoAtStart + m_undoSteps) {
        m_error = "The undo history has changed since the run (other edits or undos): use Edit > Undo step by step instead.";
        return false;
    }
    const Result r = m_registry.Run(m_host, "undo.undo", json::Value::Obj().Set("steps", json::Value::Num(m_undoSteps)));
    if (!r.ok) { m_error = r.error.message; return false; }
    Note("Undid the run's " + std::to_string(m_undoSteps) + " steps.");
    m_undoSteps = 0;
    return true;
}

} // namespace okay::automation
