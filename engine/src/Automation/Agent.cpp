// The AI agent (okay/Automation/Agent.hpp): a Messages API tool-use loop over the automation command table. Written from
// the Anthropic Messages API's public documentation (POST /v1/messages; x-api-key and anthropic-version headers; tools
// with name, description and input_schema; tool_use and tool_result blocks; stop_reason; usage) and the engine's own
// HTTP seam (okay/Platform/NativeFetch.hpp). Our own code; no SDK.
#include "okay/Automation/Agent.hpp"

#include "okay/Automation/Mcp.hpp"                  // McpServer::ToolName: the same tool names MCP agents see
#include "okay/Core/Jobs.hpp"                       // EngineJobs: the request runs on a worker
#include "okay/Core/NumberParse.hpp"                // numparse::GText, FixedText: numbers written the same on every runtime
#include "okay/Core/SafeCast.hpp"                   // SafeInt64: token counts never an undefined cast
#include "okay/Core/Paths.hpp"
#include "okay/Debug/DebugUtil.hpp"             // SpinLock: the streamed bytes handed from the worker to the frame
#include "okay/Platform/Account/AccountDetail.hpp"  // ReadSecretFile / WriteSecretFile: the key, protected per user
#include "okay/Platform/NativeFetch.hpp"            // okay::http::Send: WinHTTP / our own HTTP client

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <system_error>

namespace okay::automation {

namespace {

// Short on purpose: it is sent with every request (and Claude Code appends it to its own).
const char* const kSystemPrompt =
    "You are the AI assistant inside the OkaySpace game editor. The person chats with you about their game project and the "
    "scene that is open. Answer questions directly and briefly.\n"
    "When they ask you to do something in the editor, do it with the tools: the editor's automation commands (a tool name is "
    "a command name with '.' written as '_'). Look before you change (scene_hierarchy, scene_find, object_inspect); objects are "
    "named by id, a path such as Parent/Child, or a unique name. Prefer the specific commands; op_list and op_run reach every "
    "menu item; automation_describe explains a command.\n"
    "For a task of several steps, begin with a short numbered plan, and begin the text before each item's tools with \"Step N:\" "
    "(the editor shows it as progress). Save round trips: make independent calls together in one reply, put many edits in one call "
    "(world_build, world_place, automation_batch), and ask only for what you need (filters, limits). A list in an answer may come as "
    "{columns, rows}: one row per item. Every change is one undo step. Do not save the scene unless "
    "asked. A step the person refuses comes back as an error: respect it. A failed command says why: fix the call, do not "
    "repeat it unchanged. End a task with a short summary of what you did.\n"
    "Write Markdown: short paragraphs, lists, `code`, and fenced code blocks for scripts.";

std::string Cut(const std::string& s, std::size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;   // never inside a UTF-8 character
    return s.substr(0, n) + "... (cut: " + std::to_string(s.size() - n) + " more characters)";
}

bool UsesServerFallbacks(const std::string& model) {
    // The models the Messages API's server-side refusal fallback ("fallbacks": "default") is documented for.
    for (const char* m : {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5"})
        if (model == m) return true;
    return false;
}

bool StartsWithAny(const std::string& s, std::initializer_list<const char*> prefixes) {
    for (const char* p : prefixes) if (s.rfind(p, 0) == 0) return true;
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
        // The request runs on a worker; this frame never waits. A streamed answer's bytes are handed over under a small
        // lock as they arrive (PollChunk takes them), so the text shows while Claude writes it.
        okay::EngineJobs().Submit([s, req] {
            okay::http::Result r;
            if (req.stream) {
                r = okay::http::SendStream("POST", req.url, req.headers, req.body,
                                           [s](const char* p, std::size_t n) {
                                               okay::debugutil::SpinGuard g(s->lock);
                                               s->chunks.append(p, n);
                                               return !s->cancel.load();
                                           },
                                           [s] { return s->cancel.load(); }, 10 * 60 * 1000);
            } else {
                r = okay::http::Send("POST", req.url, req.headers, req.body, std::string(), 10 * 60 * 1000);
            }
            {
                okay::debugutil::SpinGuard g(s->lock);
                s->out.reached = r.reached;
                s->out.status = r.status;
                s->out.body = std::move(r.body);
                s->out.error = r.error;
            }
            s->done.store(true);
        }, okay::JobOptions{okay::JobPriority::Normal, "AI agent request"});
    }
    bool PollChunk(std::string& out) override {
        if (!m_s) return false;
        okay::debugutil::SpinGuard g(m_s->lock);
        if (m_s->chunks.empty()) return false;
        out += m_s->chunks;
        m_s->chunks.clear();
        return true;
    }
    bool Poll(AgentHttpResponse& out) override {
        if (!m_s || !m_s->done.load()) return false;
        {
            okay::debugutil::SpinGuard g(m_s->lock);
            out = std::move(m_s->out);
        }
        m_s.reset();
        return true;
    }
    void Abort() override {   // the worker stops reading at its next piece (or timeout check); its answer is dropped
        if (m_s) m_s->cancel.store(true);
        m_s.reset();
    }

private:
    struct Shared {
        std::atomic<bool> done{false};
        std::atomic<bool> cancel{false};
        okay::debugutil::SpinLock lock;
        std::string chunks;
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
    if (const char* e = std::getenv("OKAY_AI_API_KEY")) {   // the engine's own name first (docs/editor/ai_assistant.md)
        if (*e) { if (source) *source = "the OKAY_AI_API_KEY environment variable"; return e; }
    }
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

std::string Num(double v) { return numparse::GText(std::fabs(v) < 1e-9 ? 0.0 : v); }   // "%g", the same on every runtime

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
    : m_registry(registry), m_host(host), m_settings(std::move(settings)), m_transport(std::move(transport)), m_key(std::move(apiKey)) {
    m_settings.backend = AgentBackend::Api;
    if (m_settings.worldNotes.empty()) m_settings.worldNotes = registry.WorldNotes();
}

Agent::Agent(const Registry& registry, Host& host, AgentSettings settings, std::unique_ptr<AgentProcess> process, ApprovalGate* gate)
    : m_registry(registry), m_host(host), m_settings(std::move(settings)), m_process(std::move(process)), m_gate(gate) {
    m_settings.backend = AgentBackend::ClaudeCode;
    if (m_settings.worldNotes.empty()) m_settings.worldNotes = registry.WorldNotes();
}

// ---- ApprovalGate --------------------------------------------------------------------------------------------------

bool ApprovalGate::Needs(const Command& c, const std::string& sessionTag) const {
    if (!active || tag.empty() || sessionTag != tag) return false;
    const std::string& name = c.aliasOf.empty() ? c.name : c.aliasOf;
    if (name == "script.run") return !scriptsAllowed;
    return askAll && (c.flags & flag::Mutates) != 0;
}

bool ApprovalGate::Offers(const Command& c, const std::string& sessionTag) const {
    if (!offer || tag.empty() || sessionTag != tag) return true;
    return offer(c);
}

int ApprovalGate::Request(const std::string& command, const json::Value& params, const std::string& plain) {
    Ask a;
    a.id = m_next++;
    a.command = command;
    a.params = params;
    a.plain = plain;
    m_asks.push_back(std::move(a));
    return m_asks.back().id;
}

int ApprovalGate::Decision(int id) const {
    for (const Ask& a : m_asks) if (a.id == id) return a.decision;
    return -2;
}

void ApprovalGate::Decide(int id, bool allow) {
    for (Ask& a : m_asks) if (a.id == id && a.decision == 0) a.decision = allow ? 1 : -1;
}

const ApprovalGate::Ask* ApprovalGate::Waiting() const {
    for (const Ask& a : m_asks) if (a.decision == 0) return &a;
    return nullptr;
}

void ApprovalGate::Reset() {
    for (Ask& a : m_asks) if (a.decision == 0) a.decision = -1;
    if (m_asks.size() > 64) m_asks.erase(m_asks.begin(), m_asks.end() - 64);
    active = false;
    askAll = true;
    tag.clear();
    offer = nullptr;
}

// ---- The Claude Code backend ---------------------------------------------------------------------------------------

std::string Agent::ClaudeCodeToolName(const std::string& command) { return "mcp__okayspace__" + McpServer::ToolName(command); }

std::vector<std::string> Agent::ClaudeCodeArgs(const AgentSettings& s, const std::string& task, const std::string& sessionTag,
                                               const std::string& resume, bool fork) {
    // Written from Claude Code's public CLI reference: print mode (-p), --output-format stream-json (with --verbose),
    // --mcp-config as a JSON string, --strict-mcp-config, --tools "" (no built-in tools), --allowedTools with an MCP
    // server rule, --permission-mode dontAsk (anything not allowed is refused, nothing prompts), --max-turns,
    // --append-system-prompt, --model; --include-partial-messages (the text as it is written, as stream_event lines),
    // --resume <session> and --fork-session (a follow-up in the same chat, or going back to an earlier point of it).
    const bool chatOnly = s.chat.toolMode == chat::ToolMode::ChatOnly;
    json::Value args = json::Value::Arr();
    for (std::size_t i = 1; i < s.okayProgram.size(); ++i) args.Push(json::Value::Str(s.okayProgram[i]));
    args.Push(json::Value::Str("mcp")).Push(json::Value::Str("--editor")).Push(json::Value::Str("--session-tag")).Push(json::Value::Str(sessionTag));
    json::Value server = json::Value::Obj().Set("command", json::Value::Str(s.okayProgram.empty() ? std::string("okay") : s.okayProgram[0]))
                             .Set("args", std::move(args));
    // Chat only: no MCP server, so Claude Code is sent no tool list at all (the cheapest way to ask a question).
    const std::string mcp = chatOnly ? std::string("{\"mcpServers\":{}}")
                                     : json::Write(json::Value::Obj().Set("mcpServers", json::Value::Obj().Set("okayspace", std::move(server))));
    const std::string system = SystemPrompt(s);
    std::vector<std::string> a = s.claudeProgram;
    if (a.empty()) a.push_back("claude");
    for (const char* x : {"-p", task.c_str()}) a.push_back(x);
    a.insert(a.end(), {"--output-format", "stream-json", "--verbose", "--include-partial-messages", "--mcp-config", mcp, "--strict-mcp-config",
                       "--tools", "", "--allowedTools", "mcp__okayspace", "--permission-mode", "dontAsk",
                       "--max-turns", std::to_string(s.maxSteps < 1 ? 1 : s.maxSteps), "--append-system-prompt", system});
    if (!resume.empty()) {
        a.insert(a.end(), {"--resume", resume});
        if (fork) a.push_back("--fork-session");
    }
    if (!s.model.empty() && s.model != kDefaultAgentModel) a.insert(a.end(), {"--model", s.model});   // default: the person's own choice in Claude Code
    return a;
}

namespace {
/// Claude Code's error text in plain words, with what to do.
std::string PlanError(const std::string& text) {
    std::string low;
    for (char c : text) low.push_back((char)std::tolower((unsigned char)c));
    if (low.find("login") != std::string::npos || low.find("logged in") != std::string::npos || low.find("invalid api key") != std::string::npos ||
        low.find("authenticat") != std::string::npos)
        return "Claude Code is not signed in: run `claude` once in a terminal to sign in, then try again. (" + Cut(text, 200) + ")";
    if (low.find("limit") != std::string::npos) return "Your Claude plan's limit was reached: " + Cut(text, 300);
    return text;
}
}

void Agent::TakeClaudeCodeEvent(const json::Value& ev) {
    const json::Value* type = ev.Get("type");
    if (!type || !type->IsString()) return;
    // Token counts: Claude Code sends an "assistant" event per content block, each with the whole request's usage, and
    // its "result" carries the run's total. Adding all of them (as before) counted one request several times over.
    auto refreshTokens = [&]() {
        m_usage = m_tally.Get();
        m_inTokens = m_usage.AllInput();
        m_outTokens = m_usage.output;
    };
    if (const json::Value* sid = ev.Get("session_id")) if (sid->IsString() && !sid->string.empty()) m_sessionId = sid->string;
    if (type->string == "stream_event") {   // --include-partial-messages: the API's own stream events, for the live text
        if (const json::Value* e = ev.Get("event")) if (e->IsObject()) {
            const json::Value* et = e->Get("type");
            if (et && et->IsString() && et->string == "message_start") m_stream.Reset();
            chat::SseEvent se;
            se.event = et && et->IsString() ? et->string : std::string();
            se.data = json::Write(*e);
            const std::size_t before = m_stream.text().size();
            m_stream.Take(se);
            if (m_stream.text().size() != before) ++m_revision;
        }
        return;
    }
    if (type->string == "system") {
        if (const json::Value* servers = ev.Get("mcp_servers")) for (const json::Value& sv : servers->array) {
            const json::Value* name = sv.Get("name");
            const json::Value* st = sv.Get("status");
            if (name && name->IsString() && name->string == "okayspace" && st && st->IsString() && st->string != "connected")
                Note("Claude Code could not reach this editor (" + st->string + "); is View > Automation Link on?");
        }
        return;
    }
    if (type->string == "assistant") {
        const json::Value* msg = ev.Get("message");
        const json::Value* content = msg ? msg->Get("content") : nullptr;
        if (!content || !content->IsArray()) return;
        for (const json::Value& b : content->array) {
            const json::Value* bt = b.Get("type");
            if (!bt || !bt->IsString()) continue;
            if (bt->string == "text") {
                const json::Value* t = b.Get("text");
                if (!t || !t->IsString() || t->string.empty()) continue;
                if (m_plan.empty()) m_plan = t->string;
                m_final = t->string;
                if (!m_turnText.empty()) m_turnText += "\n\n";
                m_turnText += t->string;
                m_stream.Reset();   // the streamed copy of this text is now whole
                ++m_revision;
                Note("Claude: " + Cut(t->string, 2000));
            } else if (bt->string == "tool_use") {
                AgentStep st;
                st.index = (int)m_steps.size() + 1;
                if (const json::Value* id = b.Get("id")) if (id->IsString()) st.toolUseId = id->string;
                std::string tool;
                if (const json::Value* n = b.Get("name")) if (n->IsString()) tool = n->string;
                st.command = tool;
                for (const Command* c : m_registry.List()) if (ClaudeCodeToolName(c->name) == tool) { st.command = c->name; break; }
                if (const json::Value* in = b.Get("input")) st.params = *in;
                st.plain = Describe(m_registry, st.command, st.params);
                if (const Command* c = m_registry.Find(st.command)) st.changes = (c->flags & flag::Mutates) != 0;
                st.state = AgentStep::State::Running;
                Note("Step " + std::to_string(st.index) + ": " + st.plain + "...");
                m_steps.push_back(std::move(st));
                ++m_revision;
            }
        }
        if (msg) {
            const json::Value* id = msg->Get("id");
            if (const json::Value* u = msg->Get("usage")) m_tally.AddMessage(id && id->IsString() ? id->string : std::string(), chat::Usage::From(u));
            refreshTokens();
        }
        return;
    }
    if (type->string == "user") {
        const json::Value* msg = ev.Get("message");
        const json::Value* content = msg ? msg->Get("content") : nullptr;
        if (!content || !content->IsArray()) return;
        for (const json::Value& b : content->array) {
            const json::Value* bt = b.Get("type");
            if (!bt || !bt->IsString() || bt->string != "tool_result") continue;
            const json::Value* id = b.Get("tool_use_id");
            const json::Value* err = b.Get("is_error");
            for (AgentStep& st : m_steps) {
                if (!id || !id->IsString() || st.toolUseId != id->string) continue;
                std::string text;
                if (const json::Value* c = b.Get("content")) {
                    if (c->IsString()) text = c->string;
                    else if (c->IsArray()) for (const json::Value& x : c->array) if (const json::Value* t = x.Get("text")) if (t->IsString()) text += t->string;
                }
                json::Value parsed;
                bool ok = !(err && err->IsBool() && err->boolean);
                std::string why;
                if (json::Parse(text, parsed) && parsed.IsObject()) {
                    if (const json::Value* k = parsed.Get("ok")) if (k->IsBool()) ok = ok && k->boolean;
                    if (const json::Value* e = parsed.Get("error")) if (const json::Value* m = e->Get("message")) if (m->IsString()) why = m->string;
                    st.result = ok ? Result::Ok(parsed.Get("data") ? *parsed.Get("data") : json::Value::Obj()) : Result::Fail(code::Failed, why);
                } else {
                    why = Cut(text, 200);
                    st.result = ok ? Result::Ok() : Result::Fail(code::Failed, why);
                }
                st.state = ok ? AgentStep::State::Done : (why.find("did not allow") != std::string::npos ? AgentStep::State::Skipped : AgentStep::State::Failed);
                st.summary = st.plain + (ok ? " - done" : " - did not work: " + why);
                Note("Step " + std::to_string(st.index) + ": " + st.summary);
                ++m_revision;
            }
        }
        return;
    }
    if (type->string == "result") {
        m_gotResult = true;
        if (const json::Value* u = ev.Get("usage")) { m_tally.SetTotal(chat::Usage::From(u)); refreshTokens(); }
        const json::Value* res = ev.Get("result");
        const json::Value* isErr = ev.Get("is_error");
        const json::Value* sub = ev.Get("subtype");
        const std::string text = res && res->IsString() ? res->string : std::string();
        const bool failed = (isErr && isErr->IsBool() && isErr->boolean) || (sub && sub->IsString() && sub->string != "success");
        if (!failed) {
            if (!text.empty()) m_final = text;
            return;
        }
        if (sub && sub->IsString() && sub->string == "error_max_turns") { m_error = "The step limit (" + std::to_string(m_settings.maxSteps) + " turns) was reached."; return; }
        m_error = PlanError(text.empty() ? (sub && sub->IsString() ? sub->string : std::string("Claude Code stopped with an error.")) : text);
    }
}

void Agent::TickClaudeCode() {
    if (!m_process) return;
    std::string out, err;
    const bool alive = m_process->Poll(out, err);
    m_outBuf += out;
    m_errBuf += err;
    for (std::size_t nl; (nl = m_outBuf.find('\n')) != std::string::npos;) {
        std::string line = m_outBuf.substr(0, nl);
        m_outBuf.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        json::Value ev;
        if (!line.empty() && json::Parse(line, ev) && ev.IsObject()) TakeClaudeCodeEvent(ev);
    }
    if (m_gate && m_gate->Waiting()) {
        const ApprovalGate::Ask* w = m_gate->Waiting();
        if (m_state != State::WaitingApproval) Note("Waiting for your approval: " + w->plain);
        m_state = State::WaitingApproval;
    } else if (Running()) {
        bool open = false;
        for (const AgentStep& st : m_steps) if (st.state == AgentStep::State::Running) open = true;
        m_state = open ? State::Running : State::Thinking;
    }
    if (!alive) FinishClaudeCode();
}

void Agent::FinishClaudeCode() {
    if (m_gate) m_gate->Reset();
    const int after = m_host.UndoCount();
    m_undoSteps = m_undoAtStart >= 0 && after > m_undoAtStart ? after - m_undoAtStart : 0;
    for (AgentStep& st : m_steps) if (st.state == AgentStep::State::Running) st.state = AgentStep::State::Skipped;
    if (!m_gotResult && m_error.empty()) {
        std::string why = m_errBuf;
        while (!why.empty() && (why.back() == '\n' || why.back() == '\r' || why.back() == ' ')) why.pop_back();
        m_error = why.empty() ? "Claude Code ended without an answer (exit code " + std::to_string(m_process ? m_process->ExitCode() : -1) + ")."
                              : PlanError(Cut(why, 400));
    }
    Finish(m_error.empty() ? State::Done : State::Failed, m_error);
}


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

std::string Agent::EffortForModel(const std::string& model, const std::string& effort) {
    // From the Messages API's effort documentation: no effort on Claude Sonnet 4.5, Haiku 4.5 and older models (the
    // request is refused); Opus 4.5 takes low, medium and high; the 4.6 models have no xhigh (it came with Opus 4.7).
    // Any other id (the current models and newer ones) gets the setting as it is.
    if (effort.empty()) return effort;
    if (StartsWithAny(model, {"claude-3", "claude-haiku-4-5", "claude-sonnet-4-5", "claude-sonnet-4-0", "claude-sonnet-4-2025",
                              "claude-opus-4-0", "claude-opus-4-1", "claude-opus-4-2025"}))
        return std::string();
    if (StartsWithAny(model, {"claude-opus-4-5"}) && (effort == "xhigh" || effort == "max")) return "high";
    if (StartsWithAny(model, {"claude-opus-4-6", "claude-sonnet-4-6"}) && effort == "xhigh") return "high";
    return effort;
}

bool Agent::ToolSearchForModel(const std::string& model) {
    // The tool search tool's model list: every model from Claude Sonnet 4.5 / Haiku 4.5 / Opus 4.5 on; not Opus 4.1 and
    // older (there the tools are sent the old way, all loaded).
    return !StartsWithAny(model, {"claude-3", "claude-sonnet-4-0", "claude-sonnet-4-2025", "claude-opus-4-0", "claude-opus-4-1",
                                  "claude-opus-4-2025"});
}

std::string Agent::CutResult(const std::string& s, std::size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;   // never inside a UTF-8 character
    return s.substr(0, n) + "\n(cut: " + std::to_string(s.size() - n) + " more characters; ask for a narrower query)";
}

namespace {
/// CompactResult's walk over an answer's data (see AgentSettings::compactResults).
void CompactValue(json::Value& v, int maxItems, std::vector<std::size_t>* seen) {
    if (v.IsNumber()) {
        if (std::isfinite(v.number) && std::fabs(v.number) < 1e9 && v.number != std::floor(v.number)) {
            const double r = std::round(v.number * 1e4) / 1e4;
            v = json::Value::Num(r == 0.0 ? 0.0 : r);   // never "-0"
        }
        return;
    }
    if (v.IsString()) {
        // A long text already sent in this reply (a renderer note, a hint each answer repeats) is sent once.
        if (seen && v.string.size() >= 80) {
            const std::size_t h = std::hash<std::string>()(v.string);
            if (std::find(seen->begin(), seen->end(), h) != seen->end()) v = json::Value::Str("(the same text as in an earlier answer)");
            else seen->push_back(h);
        }
        return;
    }
    if (v.IsArray()) {
        const std::size_t n = v.array.size();
        if (maxItems > 0 && n > (std::size_t)maxItems) v.array.resize((std::size_t)maxItems);
        for (json::Value& x : v.array) CompactValue(x, maxItems, seen);
        // Three or more objects with the same keys in the same order become a table: the keys once, then a row of values
        // per object (a scene listing repeats "id", "name", "path", "components" ... on every row otherwise).
        bool table = v.array.size() >= 3;
        for (std::size_t i = 0; table && i < v.array.size(); ++i) {
            const json::Value& o = v.array[i];
            table = o.IsObject() && !o.object.empty() && o.object.size() == v.array[0].object.size();
            for (std::size_t k = 0; table && k < o.object.size(); ++k) table = o.object[k].first == v.array[0].object[k].first;
        }
        std::string more;
        if (maxItems > 0 && n > (std::size_t)maxItems)
            more = "... " + std::to_string(n - (std::size_t)maxItems) + " more not shown (" + std::to_string(n) + " in all): narrow the query (filter, limit, offset) to see them";
        if (table) {
            json::Value cols = json::Value::Arr(), rows = json::Value::Arr();
            for (const auto& kv : v.array[0].object) cols.Push(json::Value::Str(kv.first));
            for (json::Value& o : v.array) {
                json::Value row = json::Value::Arr();
                for (auto& kv : o.object) row.Push(std::move(kv.second));
                rows.Push(std::move(row));
            }
            v = json::Value::Obj().Set("columns", std::move(cols)).Set("rows", std::move(rows));
            if (!more.empty()) v.Set("more", json::Value::Str(more));
            return;
        }
        if (!more.empty()) v.array.push_back(json::Value::Str(more));
        return;
    }
    if (v.IsObject()) {
        std::vector<std::pair<std::string, json::Value>> kept;
        for (auto& kv : v.object) {
            if (kv.first == "children" && kv.second.IsArray() && kv.second.array.empty()) continue;   // a leaf: nothing to say
            CompactValue(kv.second, maxItems, seen);
            kept.push_back(std::move(kv));
        }
        v.object = std::move(kept);
    }
}
} // namespace

std::string Agent::ResultText(const Result& r, bool compact, std::size_t maxChars, int maxItems, std::vector<std::size_t>* seen) {
    if (!compact) return CutResult(json::Write(r.ToJson()), maxChars);
    json::Value v;
    if (r.ok) {
        v = r.data;   // is_error marks a failure, so a success is just its data
        if (v.IsNull()) v = json::Value::Obj().Set("ok", json::Value::Boolean(true));
    } else {
        const json::Value full = r.ToJson();
        v = json::Value::Obj().Set("error", full.Get("error") ? *full.Get("error") : json::Value());
    }
    CompactValue(v, maxItems, seen);
    return CutResult(json::Write(v), maxChars);
}

long long Agent::EstimateTokens(const json::Value& messages) { return (long long)json::Write(messages).size() / 4; }

namespace {
/// The width and height of a base64 PNG (its IHDR, the first 24 bytes); false for anything else.
bool PngSize(const std::string& b64, long long& w, long long& h) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    unsigned char raw[24];
    std::size_t n = 0;
    for (std::size_t i = 0; i + 3 < b64.size() && n + 3 <= sizeof raw; i += 4) {
        const int a = val(b64[i]), b = val(b64[i + 1]), c = val(b64[i + 2]), d = val(b64[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0) return false;
        const unsigned v = (unsigned)a << 18 | (unsigned)b << 12 | (unsigned)c << 6 | (unsigned)d;
        raw[n++] = (unsigned char)(v >> 16); raw[n++] = (unsigned char)(v >> 8); raw[n++] = (unsigned char)v;
    }
    if (n < 24 || raw[1] != 'P' || raw[2] != 'N' || raw[3] != 'G') return false;
    auto be = [&](int at) { return (long long)raw[at] << 24 | (long long)raw[at + 1] << 16 | (long long)raw[at + 2] << 8 | (long long)raw[at + 3]; };
    w = be(16);
    h = be(20);
    return w > 0 && h > 0;
}

/// A picture's tokens as the Messages API documents them: width x height / 750, after a big one is scaled down to fit
/// 1568 pixels on its long side (about 1,600 tokens at most). An unreadable one counts as the most.
long long ImageTokens(const json::Value& block) {
    const json::Value* src = block.Get("source");
    const json::Value* data = src ? src->Get("data") : nullptr;
    long long w = 0, h = 0;
    if (!data || !data->IsString() || !PngSize(data->string, w, h)) return 1600;
    double fw = (double)w, fh = (double)h;
    const double longSide = std::max(fw, fh);
    if (longSide > 1568.0) { fw *= 1568.0 / longSide; fh *= 1568.0 / longSide; }
    return std::max(1LL, (long long)std::ceil(fw * fh / 750.0));
}

/// `v` with every image block replaced by a short stub; counts the pictures and their tokens on the way.
void StripImages(json::Value& v, int& images, long long& tokens) {
    if (v.IsArray()) { for (json::Value& x : v.array) StripImages(x, images, tokens); return; }
    if (!v.IsObject()) return;
    const json::Value* t = v.Get("type");
    if (t && t->IsString() && t->string == "image") {
        ++images;
        tokens += ImageTokens(v);
        v = json::Value::Obj().Set("type", json::Value::Str("image"));
        return;
    }
    for (auto& kv : v.object) StripImages(kv.second, images, tokens);
}
} // namespace

AgentRequestStats Agent::EstimateRequest(const json::Value& body) {
    AgentRequestStats st;
    if (const json::Value* sys = body.Get("system")) st.systemTokens = (long long)(sys->IsString() ? sys->string.size() : json::Write(*sys).size()) / 4;
    if (const json::Value* tools = body.Get("tools")) if (tools->IsArray())
        for (const json::Value& t : tools->array) {
            ++st.toolsSent;
            const json::Value* d = t.Get("defer_loading");
            if (d && d->IsBool() && d->boolean) { ++st.toolsDeferred; continue; }   // read only once Claude searches for it
            st.toolsTokens += (long long)json::Write(t).size() / 4;
        }
    const json::Value* m = body.Get("messages");
    if (m) {
        json::Value copy = *m;
        StripImages(copy, st.images, st.imageTokens);
        st.messagesTokens = (long long)json::Write(copy).size() / 4;
    }
    // Context editing (clear_tool_uses): over the trigger, the API clears every command answer but the newest `keep`
    // ones, when that clears at least clear_at_least tokens. Counted here as the API documents it.
    const json::Value* cm = body.Get("context_management");
    const json::Value* edits = cm ? cm->Get("edits") : nullptr;
    if (m && m->IsArray() && edits && edits->IsArray()) for (const json::Value& e : edits->array) {
        const json::Value* type = e.Get("type");
        if (!type || !type->IsString() || type->string.rfind("clear_tool_uses", 0) != 0) continue;
        auto num = [&](const char* k) { const json::Value* o = e.Get(k); const json::Value* v = o ? o->Get("value") : nullptr; return v && v->IsNumber() ? (long long)v->number : 0LL; };
        const long long trigger = num("trigger"), keep = num("keep"), atLeast = num("clear_at_least");
        if (st.EstimatedInput() <= trigger) continue;
        struct R { long long text, img; int images; };
        std::vector<R> results;
        for (const json::Value& msg : m->array) if (const json::Value* c = msg.Get("content")) if (c->IsArray())
            for (const json::Value& b : c->array) {
                const json::Value* bt = b.Get("type");
                if (!bt || !bt->IsString() || bt->string != "tool_result") continue;
                json::Value inner = b.Get("content") ? *b.Get("content") : json::Value();
                R r{0, 0, 0};
                StripImages(inner, r.images, r.img);
                r.text = (long long)json::Write(inner).size() / 4;
                results.push_back(r);
            }
        if ((long long)results.size() <= keep) continue;
        long long text = 0, img = 0;
        int pics = 0;
        for (std::size_t i = 0; i + (std::size_t)keep < results.size(); ++i) { text += results[i].text; img += results[i].img; pics += results[i].images; }
        if (text + img < atLeast) continue;
        st.messagesTokens -= text;
        st.imageTokens -= img;
        st.images -= pics;
        st.clearedTokens += text + img;
    }
    return st;
}

std::string Agent::TokenReport() const {
    if (m_stats.empty()) return onPlan() ? std::string("Claude Code counts its own tokens: ") + std::to_string(tokensUsed()) + " so far." : std::string();
    long long sys = 0, tools = 0, msgs = 0, img = 0, cleared = 0;
    double secs = 0;
    for (const AgentRequestStats& r : m_stats) {
        sys += r.systemTokens; tools += r.toolsTokens; msgs += r.messagesTokens; img += r.imageTokens; secs += r.seconds; cleared += r.clearedTokens;
    }
    const AgentRequestStats& last = m_stats.back();
    std::string s = std::to_string(m_stats.size()) + (m_stats.size() == 1 ? " request" : " requests") + ", " + chat::Grouped(tokensUsed()) + " tokens";
    if (!onPlan()) s += ", about $" + numparse::FixedText(costUsd(), 3);
    s += ".\nRead by Claude over all requests (estimated): instructions " + chat::Grouped(sys) + ", tool list " + chat::Grouped(tools) +
         ", conversation " + chat::Grouped(msgs) + ", pictures " + chat::Grouped(img) + ".";
    if (cleared > 0) s += "\nOld command answers cleared by the API: " + chat::Grouped(cleared) + " (estimated).";
    s += "\nThe last request: " + chat::Grouped(last.EstimatedInput()) + " tokens (" + std::to_string(last.toolsSent - last.toolsDeferred) + " of " +
         std::to_string(last.toolsSent) + " tool definitions loaded, " + std::to_string(last.images) + " pictures).";
    if (m_usage.cacheRead + m_usage.cacheWrite > 0)
        s += "\nFrom the cache: " + chat::Grouped(m_usage.cacheRead) + " read (a tenth of the price), " + chat::Grouped(m_usage.cacheWrite) + " written.";
    // The biggest command answers: what to narrow first.
    std::vector<const AgentStep*> big;
    for (const AgentStep& st : m_steps) if (st.sentChars > 0) big.push_back(&st);
    std::sort(big.begin(), big.end(), [](const AgentStep* a, const AgentStep* b) { return a->sentChars > b->sentChars; });
    if (!big.empty()) {
        s += "\nBiggest answers:";
        for (std::size_t i = 0; i < big.size() && i < 3; ++i) s += (i ? ", " : " ") + big[i]->command + " (" + chat::Grouped(big[i]->sentChars / 4) + ")";
        s += ".";
    }
    s += "\nWaiting for Claude: " + numparse::FixedText(secs, 1) + " s.";
    return s;
}

bool Agent::TrimOldResults(json::Value& messages, long long overTokens, int keep) {
    if (overTokens <= 0 || !messages.IsArray() || EstimateTokens(messages) <= overTokens) return false;
    // The ids of the last `keep` tool calls: their answers stay.
    std::vector<std::string> recent;
    for (std::size_t i = messages.array.size(); i-- > 0 && (int)recent.size() < keep;) {
        const json::Value* content = messages.array[i].Get("content");
        if (!content || !content->IsArray()) continue;
        for (std::size_t k = content->array.size(); k-- > 0 && (int)recent.size() < keep;) {
            const json::Value& b = content->array[k];
            const json::Value* t = b.Get("type");
            const json::Value* id = b.Get("id");
            if (t && t->IsString() && t->string == "tool_use" && id && id->IsString()) recent.push_back(id->string);
        }
    }
    bool changed = false;
    for (json::Value& m : messages.array) {
        json::Value* content = nullptr;
        for (auto& kv : m.object) if (kv.first == "content") content = &kv.second;
        if (!content || !content->IsArray()) continue;
        std::vector<json::Value> kept;
        for (json::Value& b : content->array) {
            const json::Value* t = b.Get("type");
            const std::string type = t && t->IsString() ? t->string : std::string();
            if (type == "thinking" || type == "redacted_thinking") { changed = true; continue; }   // tied to the unedited history
            if (type == "tool_result") {
                const json::Value* id = b.Get("tool_use_id");
                const bool keepIt = id && id->IsString() && std::find(recent.begin(), recent.end(), id->string) != recent.end();
                const json::Value* c = b.Get("content");
                if (!keepIt && !(c && c->IsString() && c->string == kRemovedResult)) {
                    b.Set("content", json::Value::Str(kRemovedResult));
                    changed = true;
                }
            }
            kept.push_back(std::move(b));
        }
        // An answer that was only thinking (stopped while Claude thought) would be left empty, and the API refuses a
        // message with no content: a short note takes its place.
        if (kept.empty() && !content->array.empty())
            kept.push_back(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("(earlier reasoning removed)")));
        content->array = std::move(kept);
    }
    return changed;
}

std::string Agent::SystemPrompt(const AgentSettings& s) {
    std::string p = kSystemPrompt;
    // The world notes only matter when Claude can act: a chat with no tools keeps the short prompt.
    if (s.chat.toolMode != chat::ToolMode::ChatOnly && !s.worldNotes.empty()) p += "\n" + s.worldNotes;
    const std::string add = s.chat.PromptAddendum();
    if (!add.empty()) p += "\n" + add;
    return p;
}

int Agent::DropOldImages(json::Value& messages, int keep) {
    if (keep <= 0 || !messages.IsArray()) return 0;
    // Every picture, oldest first: (message, tool_result block, block inside its content).
    struct At { std::size_t m, b, k; };
    std::vector<At> found;
    for (std::size_t m = 0; m < messages.array.size(); ++m) {
        const json::Value* content = messages.array[m].Get("content");
        if (!content || !content->IsArray()) continue;
        for (std::size_t b = 0; b < content->array.size(); ++b) {
            const json::Value* inner = content->array[b].Get("content");
            if (!inner || !inner->IsArray()) continue;
            for (std::size_t k = 0; k < inner->array.size(); ++k) {
                const json::Value* t = inner->array[k].Get("type");
                if (t && t->IsString() && t->string == "image") found.push_back({m, b, k});
            }
        }
    }
    if ((int)found.size() <= keep) return 0;
    auto field = [](json::Value& v, const char* key) -> json::Value* { for (auto& kv : v.object) if (kv.first == key) return &kv.second; return nullptr; };
    const std::size_t drop = found.size() - (std::size_t)keep;
    for (std::size_t i = 0; i < drop; ++i) {
        json::Value* content = field(messages.array[found[i].m], "content");
        json::Value* inner = content ? field(content->array[found[i].b], "content") : nullptr;
        if (!inner) continue;
        inner->array[found[i].k] = json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(kRemovedImage));
    }
    return (int)drop;
}

json::Value Agent::RequestBody() const {
    const chat::ChatSettings& cs = m_settings.chat;
    json::Value body = json::Value::Obj();
    body.Set("model", json::Value::Str(m_settings.model));
    body.Set("max_tokens", json::Value::Num(m_settings.maxOutputTokens));
    // The system prompt is one text block with its own cache breakpoint: the tools and the prompt (the part that never
    // changes in a chat) are read from the cache even when the conversation after them changes. The top-level
    // cache_control below caches the growing conversation too.
    body.Set("system", json::Value::Arr().Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(SystemPrompt(m_settings)))
                                                   .Set("cache_control", json::Value::Obj().Set("type", json::Value::Str("ephemeral")))));
    // Only the tools the chat's settings offer: none in "chat only", the read-only ones in "look only", and only the
    // chosen groups. The whole table is the biggest part of each request, so this is where the tokens are saved.
    // With tool search (the default), every allowed tool is sent with "defer_loading": true after the one tool that is
    // not deferred (the search tool; the API refuses a request whose tools are all deferred), and Claude loads only the
    // definitions it looks up. The tools are sorted by name so the list is the same bytes on every request (the cached
    // prefix: tools, system, earlier messages).
    if (cs.toolMode != chat::ToolMode::ChatOnly) {
        const bool toolSearch = cs.toolSearch && ToolSearchForModel(m_settings.model);
        std::vector<json::Value> allowed;
        for (json::Value& t : ToolsJson(m_registry).array) {
            const json::Value* n = t.Get("name");
            const Command* c = nullptr;
            if (n && n->IsString()) for (const Command* x : m_registry.List()) if (McpServer::ToolName(x->name) == n->string) { c = x; break; }
            if (c && !cs.ToolAllowed(c->name, (c->flags & flag::Mutates) != 0)) continue;
            if (cs.stream) t.Set("eager_input_streaming", json::Value::Boolean(true));   // a long script arrives as it is written
            if (toolSearch) t.Set("defer_loading", json::Value::Boolean(true));
            allowed.push_back(std::move(t));
        }
        auto nameOf = [](const json::Value& t) { const json::Value* n = t.Get("name"); return n && n->IsString() ? n->string : std::string(); };
        std::stable_sort(allowed.begin(), allowed.end(), [&](const json::Value& a, const json::Value& b) { return nameOf(a) < nameOf(b); });
        if (!allowed.empty()) {
            json::Value tools = json::Value::Arr();
            if (toolSearch) tools.Push(json::Value::Obj().Set("type", json::Value::Str(kToolSearchType)).Set("name", json::Value::Str(kToolSearchName)));
            for (json::Value& t : allowed) tools.Push(std::move(t));
            body.Set("tools", std::move(tools));
        }
    }
    body.Set("messages", m_messages);
    body.Set("cache_control", json::Value::Obj().Set("type", json::Value::Str("ephemeral")));   // the tools and history are re-sent each turn
    if (m_settings.clearOverTokens > 0 && cs.toolMode != chat::ToolMode::ChatOnly && ContextEditingForModel(m_settings.model)) {
        // Every call of the latest turn stays (Claude has not read their answers yet), and at least keepResults.
        int lastTurn = 0;
        for (std::size_t i = m_messages.array.size(); i-- > 0;) {
            const json::Value* role = m_messages.array[i].Get("role");
            if (!role || !role->IsString() || role->string != "assistant") continue;
            if (const json::Value* c = m_messages.array[i].Get("content")) if (c->IsArray())
                for (const json::Value& b : c->array) if (const json::Value* t = b.Get("type")) lastTurn += t->IsString() && t->string == "tool_use";
            break;
        }
        auto amount = [](const char* type, long long v) { return json::Value::Obj().Set("type", json::Value::Str(type)).Set("value", json::Value::Num((double)v)); };
        json::Value edit = json::Value::Obj().Set("type", json::Value::Str("clear_tool_uses_20250919"))
                               .Set("trigger", amount("input_tokens", m_settings.clearOverTokens))
                               .Set("keep", amount("tool_uses", std::max<long long>(std::max(1, m_settings.keepResults), lastTurn)))
                               .Set("clear_at_least", amount("input_tokens", std::max<long long>(0, m_settings.clearAtLeast)));
        body.Set("context_management", json::Value::Obj().Set("edits", json::Value::Arr().Push(std::move(edit))));
    }
    if (UsesServerFallbacks(m_settings.model)) body.Set("fallbacks", json::Value::Str("default"));
    const std::string effort = EffortForModel(m_settings.model, cs.effort);
    if (!effort.empty()) body.Set("output_config", json::Value::Obj().Set("effort", json::Value::Str(effort)));
    if (cs.useTemperature) body.Set("temperature", json::Value::Num(cs.temperature));
    if (cs.stream) body.Set("stream", json::Value::Boolean(true));
    return body;
}

void Agent::Note(const std::string& line) { m_log.push_back(line); ++m_revision; }

double Agent::costUsd() const {
    if (onPlan()) return 0.0;   // on the person's Claude plan: no per-token price here
    double in = 0, out = 0;
    AgentPrices(m_settings.model, in, out);
    if (in == 0.0 && out == 0.0) AgentPrices(kDefaultAgentModel, in, out);   // an unknown model is estimated at the default's price
    // Cached input has its own price: a cache read costs a tenth of the input price, writing the (5-minute) cache a
    // quarter more. Counting every cached token at the full price made a cached chat look up to ten times dearer, so
    // the cost limit stopped replies far too early.
    const double input = (double)m_usage.input * in + (double)m_usage.cacheWrite * in * 1.25 + (double)m_usage.cacheRead * in * 0.1;
    return input / 1e6 + (double)m_outTokens / 1e6 * out;
}

bool Agent::OverLimit(std::string& why) const {
    if (onPlan()) return false;   // Claude Code keeps its own limit (--max-turns)
    int ran = 0;
    for (const AgentStep& s : m_steps) if (s.state == AgentStep::State::Done || s.state == AgentStep::State::Failed) ++ran;
    if (ran >= m_settings.maxSteps) { why = "The step limit (" + std::to_string(m_settings.maxSteps) + " commands) was reached."; return true; }
    if (m_settings.maxTokens > 0 && tokensUsed() >= m_settings.maxTokens) { why = "The token limit (" + std::to_string(m_settings.maxTokens) + ") was reached."; return true; }
    if (m_settings.maxCostUsd > 0 && costUsd() >= m_settings.maxCostUsd) {
        why = "The cost limit ($" + numparse::FixedText(m_settings.maxCostUsd, 2) + ") was reached.";
        return true;
    }
    return false;
}

bool Agent::Start(const std::string& task) { return Begin(task, false); }
bool Agent::Continue(const std::string& text) { return Begin(text, true); }

std::string Agent::replyText() const {
    const std::string& live = m_stream.text();
    if (live.empty()) return m_turnText;
    if (m_turnText.empty()) return live;
    return m_turnText + "\n\n" + live;
}

chat::Usage Agent::usage() const { return m_usage; }

bool Agent::Begin(const std::string& task, bool followUp) {
    if (Running()) { m_error = "A run is going on; stop it first."; return false; }
    std::string t = task;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
    if (t.empty()) { m_error = "Type what the agent should do."; return false; }
    if (!onPlan() && m_key.empty()) { m_error = "No API key: set ANTHROPIC_API_KEY or save a key for this user."; return false; }
    if (!onPlan() && !m_transport) { m_error = "This build has no way to reach the API."; return false; }
    if (onPlan() && !m_process) { m_error = "Claude Code was not found on this computer."; return false; }
    m_task = t;
    m_plan.clear(); m_final.clear(); m_error.clear();
    m_steps.clear(); m_log.clear(); m_queue.clear();
    m_inTokens = m_outTokens = 0;
    m_requests = 0;
    m_undoSteps = 0;
    m_undoAtStart = m_host.UndoCount();
    m_askAlways = m_settings.askFirst;
    m_pendingResults = json::Value::Arr();
    m_turnText.clear();
    m_stream.Reset();
    m_sse.Reset();
    m_streamFed = 0;
    m_tally.Reset();
    m_usage = chat::Usage();
    m_stats.clear();
    m_events.clear();
    m_seenTexts.clear();
    m_planMarker = 0;
    m_startedAt = std::chrono::steady_clock::now();
    m_endedAt = {};
    ++m_revision;
    if (!followUp) {   // a new conversation
        m_messages = json::Value::Arr();
        m_resume.clear();
        m_fork = false;
    } else if (onPlan() && m_resume.empty() && !m_fork && !m_sessionId.empty()) {
        m_resume = m_sessionId;   // the same Claude Code session goes on
    }
    if (!m_messages.IsArray()) m_messages = json::Value::Arr();
    // The history must alternate and every tool_use needs its tool_result. A turn that was stopped (or failed) mid-way
    // may end with Claude's tool calls unanswered, or with the person's message unanswered: the new text joins that.
    json::Value userContent = json::Value::Arr();
    if (!m_messages.array.empty()) {
        json::Value& last = m_messages.array.back();
        const json::Value* role = last.Get("role");
        if (role && role->IsString() && role->string == "assistant") {
            if (const json::Value* content = last.Get("content")) if (content->IsArray())
                for (const json::Value& b : content->array) {
                    const json::Value* t = b.Get("type");
                    const json::Value* id = b.Get("id");
                    if (t && t->IsString() && t->string == "tool_use" && id && id->IsString())
                        userContent.Push(json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str(id->string))
                                             .Set("content", json::Value::Str("Not run: the person stopped this step.")).Set("is_error", json::Value::Boolean(true)));
                }
        } else if (role && role->IsString() && role->string == "user") {
            const json::Value* content = last.Get("content");
            if (content && content->IsString()) userContent.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(content->string)));
            else if (content && content->IsArray()) for (const json::Value& b : content->array) userContent.Push(b);
            m_messages.array.pop_back();
        }
    }
    // A long chat: the old command answers are replaced by a short note, once, here at the start of a follow-up (not in
    // the middle of a reply's tool calls, and not on every turn, so the cached prefix is rewritten only this once).
    if (followUp && !onPlan()) {
        const bool trimmed = TrimOldResults(m_messages, m_settings.trimHistoryTokens, m_settings.keepResults);
        if (trimmed) Note("The chat is long: old command answers were replaced by a short note to save tokens.");
        // Old pictures leave here too (never in the middle of a reply): the history is edited once, so every thinking
        // block goes with them (Claude's thinking is tied to the history it saw; none is replayed after an edit).
        if (const int dropped = DropOldImages(m_messages, m_settings.keepImages)) {
            if (!trimmed) StripThinking(m_messages);
            Note("Old pictures (" + std::to_string(dropped) + ") were taken out of the conversation to save tokens.");
        }
    }
    if (userContent.array.empty()) {
        m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", json::Value::Str(m_task)));
    } else {
        userContent.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(m_task)));
        m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", std::move(userContent)));
    }
    Note("Task: " + m_task);
    Event(AgentEvent::Kind::Started, 0, m_task);
    if (onPlan()) {
        // A session tag the run's okay mcp hands to the editor, so the approval gate asks only for this run's calls.
        std::uint8_t raw[12];
        if (!account::detail::OsRandom(raw, sizeof raw)) for (std::size_t i = 0; i < sizeof raw; ++i) raw[i] = (std::uint8_t)(std::rand() & 0xFF);
        m_tag.clear();
        for (std::uint8_t b : raw) { static const char* h = "0123456789abcdef"; m_tag += h[b >> 4]; m_tag += h[b & 15]; }
        m_outBuf.clear();
        m_errBuf.clear();
        m_gotResult = false;
        if (m_gate) {
            m_gate->Reset();
            m_gate->active = true;
            m_gate->askAll = m_settings.askFirst;
            m_gate->scriptsAllowed = m_settings.allowScripts;
            m_gate->tag = m_tag;
        }
        if (m_settings.chat.toolMode != chat::ToolMode::ChatOnly && m_gate) {
            const chat::ChatSettings cs = m_settings.chat;
            m_gate->offer = [cs](const Command& c) {
                const std::string& name = c.aliasOf.empty() ? c.name : c.aliasOf;
                return cs.ToolAllowed(name, (c.flags & flag::Mutates) != 0);
            };
        }
        std::string err;
        const std::string resume = m_resume;
        const bool fork = m_fork;
        m_resume.clear();
        m_fork = false;
        if (!m_process->Start(ClaudeCodeArgs(m_settings, m_task, m_tag, resume, fork), err)) {
            if (m_gate) m_gate->Reset();
            m_error = err.empty() ? "Claude Code could not be started." : err;
            Note("Failed: " + m_error);
            m_state = State::Failed;
            return false;
        }
        m_state = State::Thinking;
        Note("Claude Code is working on your Claude plan...");
        return true;
    }
    SendRequest();
    return true;
}

void Agent::SendRequest() {
    std::string why;
    if (OverLimit(why)) { Finish(State::Stopped, why); return; }
    AgentHttpRequest req;
    req.url = m_settings.endpoint;
    req.headers = {"content-type: application/json", "anthropic-version: 2023-06-01", "x-api-key: " + m_key};
    const json::Value body = RequestBody();
    std::string betas;
    if (UsesServerFallbacks(m_settings.model)) betas = "server-side-fallback-2026-07-01";
    if (body.Get("context_management")) betas += (betas.empty() ? "" : ",") + std::string(kContextEditingBeta);
    if (!betas.empty()) req.headers.push_back("anthropic-beta: " + betas);
    req.body = json::Write(body);
    req.stream = m_settings.chat.stream;
    m_stats.push_back(EstimateRequest(body));
    m_stats.back().request = m_requests + 1;
    m_sentAt = std::chrono::steady_clock::now();
    m_sse.Reset();
    m_stream.Reset();
    m_streamFed = 0;
    ++m_requests;
    m_state = State::Thinking;
    m_inFlight = true;
    Note("Asking " + m_settings.model + " (request " + std::to_string(m_requests) + ")...");
    Event(AgentEvent::Kind::Request, m_requests, "Asking Claude (request " + std::to_string(m_requests) + ")");
    m_transport->Start(req);
}

void Agent::Tick() {
    if (onPlan()) { if (Running()) TickClaudeCode(); return; }
    if (m_state == State::Thinking && m_inFlight) {
        std::string bytes;
        if (m_transport->PollChunk(bytes)) TakeStreamBytes(bytes);
        AgentHttpResponse r;
        if (m_transport->Poll(r)) { m_inFlight = false; TakeResponse(r); }
        return;
    }
    if (m_state == State::Running && !m_queue.empty()) {
        // The turn's commands run here, a few milliseconds' worth per tick (never the whole turn in one frame).
        if (m_steps[m_queue.front()].job.empty()) { RunNextTool(); return; }
        AgentStep& s = m_steps[m_queue.front()];
        if (m_host.jobs().Running() > 0) m_host.jobs().Pump(m_host, 8.0);
        const JobInfo* j = m_host.jobs().Find(s.job);
        if (!j) { FinishTool(s, Result::Fail(code::Internal, "The job was lost.")); return; }
        if (j->state == JobInfo::State::Running) return;
        FinishTool(s, j->result);
    }
}

void Agent::TakeStreamBytes(const std::string& bytes) {
    // Only a streamed 200 answer is events; an error answer is one JSON object (TakeResponse reads it whole).
    m_streamFed += bytes.size();
    std::vector<chat::SseEvent> events;
    m_sse.Feed(bytes, events);
    const std::size_t before = m_stream.text().size();
    for (const chat::SseEvent& e : events) m_stream.Take(e);
    if (m_stream.text().size() != before) ++m_revision;
}

void Agent::TakeResponse(const AgentHttpResponse& r) {
    // A streamed answer: the bytes not seen yet go through the parser, and the events become the same message a
    // non-streamed answer is (so everything below reads one shape).
    bool streamed = false;
    std::vector<std::string> badInputs;
    AgentHttpResponse whole = r;
    if (r.reached && r.status == 200) {
        std::size_t i = 0;
        while (i < r.body.size() && (r.body[i] == ' ' || r.body[i] == '\n' || r.body[i] == '\r')) ++i;
        if (i < r.body.size() && r.body[i] != '{') {
            streamed = true;
            if (m_streamFed < r.body.size()) TakeStreamBytes(r.body.substr(m_streamFed));
            std::vector<chat::SseEvent> tail;
            m_sse.Finish(tail);
            for (const chat::SseEvent& e : tail) m_stream.Take(e);
            if (m_stream.failed()) { const std::string why = m_stream.error(); m_stream.Reset(); Finish(State::Failed, "The Anthropic API stopped the answer: " + why); return; }
            if (!m_stream.started()) { m_stream.Reset(); Finish(State::Failed, "The API's streamed answer had no message."); return; }
            // No message_stop: the connection ended in the middle of the answer. What arrived is not the whole answer (a
            // tool call in it may have lost its input), so nothing in it is run.
            if (!m_stream.done()) {
                m_stream.Reset();
                Finish(State::Failed, "The answer was cut off: the connection ended before the end of the answer. Try again.");
                return;
            }
            whole.body = json::Write(m_stream.Message());
            badInputs = m_stream.badToolInputs();
            m_stream.Reset();
        }
    }
    (void)streamed;
    const AgentHttpResponse& rr = whole;
    if (!rr.reached) { Finish(State::Failed, "The Anthropic API could not be reached: " + (r.error.empty() ? std::string("no answer") : r.error)); return; }
    json::Value v;
    std::string why;
    const bool parsed = json::Parse(rr.body, v, &why);
    if (r.status != 200) {
        std::string msg;
        if (parsed) if (const json::Value* e = v.Get("error")) if (const json::Value* m = e->Get("message")) if (m->IsString()) msg = m->string;
        std::string hint;
        if (r.status == 401) hint = " (the API key was refused: check it)";
        else if (r.status == 429 || r.status == 529) hint = " (the service is busy or the account's rate limit was reached: try again in a minute)";
        else if (r.status == 413) hint = " (the request is too big: start a new chat, or offer fewer tool groups)";
        else if (r.status >= 500) hint = " (a problem on the service's side: try again in a minute)";
        Finish(State::Failed, "The Anthropic API answered " + std::to_string(r.status) + hint + (msg.empty() ? std::string(".") : ": " + msg));
        return;
    }
    if (!parsed) { Finish(State::Failed, "The API's answer is not JSON: " + why); return; }
    if (const json::Value* u = v.Get("usage")) {
        auto n = [&](const char* k) { const json::Value* x = u->Get(k); return x && x->IsNumber() ? SafeInt64(x->number) : 0LL; };
        // Cached input is counted as input (the limit is about what the run handles); the cost estimate uses list prices.
        m_inTokens += n("input_tokens") + n("cache_creation_input_tokens") + n("cache_read_input_tokens");
        m_outTokens += n("output_tokens");
        m_usage += chat::Usage::From(u);
        if (!m_stats.empty()) m_stats.back().usage = chat::Usage::From(u);
    }
    if (!m_stats.empty()) m_stats.back().seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_sentAt).count();
    const json::Value* content = v.Get("content");
    const json::Value* stop = v.Get("stop_reason");
    const std::string stopReason = stop && stop->IsString() ? stop->string : std::string();
    if (stopReason == "refusal") { Finish(State::Failed, "The model declined this task."); return; }
    if (!content || !content->IsArray()) { Finish(State::Failed, "The API's answer has no content."); return; }
    // The assistant's turn goes back into the conversation unchanged (thinking blocks included, as the API asks).
    m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("assistant")).Set("content", *content));
    {
        int calls = 0;
        for (const json::Value& b : content->array) if (const json::Value* t = b.Get("type")) calls += t->IsString() && t->string == "tool_use";
        Event(AgentEvent::Kind::Answer, m_requests, calls ? std::to_string(calls) + (calls == 1 ? " step to run" : " steps to run") : std::string("an answer"));
    }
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
            m_planMarker = std::max(m_planMarker, StepMarker(t->string));
            if (!m_turnText.empty()) m_turnText += "\n\n";
            m_turnText += t->string;
            ++m_revision;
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
            ++m_revision;
            if (std::find(badInputs.begin(), badInputs.end(), s.toolUseId) != badInputs.end()) {
                // The streamed input was cut off or is not JSON: never run a guess; tell Claude so it can send it again.
                s.state = AgentStep::State::Failed;
                s.summary = s.plain + " - did not work: its input arrived incomplete";
                Note("Step " + std::to_string(s.index) + ": " + s.summary);
                m_pendingResults.Push(json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str(s.toolUseId))
                                          .Set("content", json::Value::Str("INVALID_JSON: the tool input was incomplete or not valid JSON. Send the call again."))
                                          .Set("is_error", json::Value::Boolean(true)));
                m_steps.push_back(std::move(s));
                continue;
            }
            if (!m_stats.empty()) ++m_stats.back().toolCalls;
            m_steps.push_back(std::move(s));
            m_queue.push_back(m_steps.size() - 1);
        }
    }
    if (m_queue.empty() && !m_pendingResults.array.empty()) {
        if (stopReason == "max_tokens") { Finish(State::Failed, "The answer reached its length limit in the middle of a step (raise Max output tokens)."); return; }
        m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", m_pendingResults));
        m_pendingResults = json::Value::Arr();
        SendRequest();
        return;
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
    if (m_state != State::WaitingApproval) return nullptr;
    if (onPlan()) {
        const ApprovalGate::Ask* w = m_gate ? m_gate->Waiting() : nullptr;
        if (!w) return nullptr;
        static thread_local AgentStep view;   // a view of the gate's request in the shape the panel draws
        view = AgentStep();
        view.index = (int)m_steps.size();
        view.command = w->command;
        view.params = w->params;
        view.plain = w->plain;
        view.state = AgentStep::State::WaitingApproval;
        return &view;
    }
    if (m_queue.empty()) return nullptr;
    return &m_steps[m_queue.front()];
}

void Agent::RunNextTool() {
    // Commands run until the tick's time is used up; what is left of the turn waits for the next tick (Tick calls this
    // again). Running a whole turn here, one command calling the next, held the editor's frame for as long as all of
    // them took together: dozens of commands, each closing an undo step (the scene written out to compare).
    const auto began = std::chrono::steady_clock::now();
    bool first = true;
    while (!m_queue.empty() && m_state == State::Running) {
        if (!first && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() >= m_settings.tickBudgetMs) return;
        first = false;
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
            Event(AgentEvent::Kind::StepWaiting, s.index, s.plain);
            return;
        }
        s.state = AgentStep::State::Running;
        Event(AgentEvent::Kind::StepStarted, s.index, s.plain);
        s.undoSteps = m_host.UndoCount();   // the count before; FinishTool turns it into the steps this command made
        RunOptions ro;
        ro.background = true;   // a long command goes on as a job; Tick follows it
        Result r = m_registry.Run(m_host, s.command, s.params, ro);
        if (!r.job.empty()) {
            s.job = r.job;
            Note("Step " + std::to_string(s.index) + ": " + s.plain + " (running...)");
            return;   // Tick finishes it
        }
        FinishTool(s, std::move(r));   // the last one of the turn sends the results (the state is then Thinking)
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
    Event(r.ok ? AgentEvent::Kind::StepDone : r.error.code == code::Refused ? AgentEvent::Kind::StepSkipped : AgentEvent::Kind::StepFailed, s.index, s.summary);
    // The tool_result: the command's answer as JSON text (cut to a size), and the pictures it made.
    json::Value blocks = json::Value::Arr();
    const std::string text = ResultText(r, m_settings.compactResults, (std::size_t)std::max(200, m_settings.resultChars), m_settings.resultItems, &m_seenTexts);
    s.sentChars = (int)text.size();
    s.sentImages = (int)r.attachments.size();
    blocks.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(text)));
    for (const Attachment& a : r.attachments)
        blocks.Push(json::Value::Obj().Set("type", json::Value::Str("image"))
                        .Set("source", json::Value::Obj().Set("type", json::Value::Str("base64")).Set("media_type", json::Value::Str(a.mimeType)).Set("data", json::Value::Str(a.base64))));
    json::Value tr = json::Value::Obj().Set("type", json::Value::Str("tool_result")).Set("tool_use_id", json::Value::Str(s.toolUseId)).Set("content", std::move(blocks));
    if (!r.ok) tr.Set("is_error", json::Value::Boolean(true));
    m_pendingResults.Push(std::move(tr));
    s.result = std::move(r);
    s.result.attachments.clear();   // the picture is in the conversation now; a second copy per step only grows memory
    if (!m_queue.empty()) m_queue.erase(m_queue.begin());
    if (m_state != State::Running && m_state != State::WaitingApproval) return;   // stopped meanwhile
    m_state = State::Running;
    if (!m_queue.empty()) return;   // RunNextTool (this tick, or the next one) runs the rest of the turn
    // Every tool_use of the turn has its result: all of them go back in one user message.
    m_messages.Push(json::Value::Obj().Set("role", json::Value::Str("user")).Set("content", m_pendingResults));
    m_pendingResults = json::Value::Arr();
    SendRequest();   // the history only grows during a reply: old answers and pictures are cleared on the API's side
}

void Agent::Approve(bool yes, bool always) {
    if (onPlan()) {
        if (m_state != State::WaitingApproval || !m_gate || !m_gate->Waiting()) return;
        if (yes && always) m_gate->askAll = false;
        m_gate->Decide(m_gate->Waiting()->id, yes);
        m_state = State::Running;
        return;
    }
    if (m_state != State::WaitingApproval || m_queue.empty()) return;
    AgentStep& s = m_steps[m_queue.front()];
    m_state = State::Running;
    if (!yes) {
        s.undoSteps = m_host.UndoCount();
        FinishTool(s, Result::Fail(code::Refused, "The person did not allow this step."));
        if (s.state == AgentStep::State::Failed) s.state = AgentStep::State::Skipped;
        if (m_state == State::Running && !m_queue.empty()) RunNextTool();   // the next step asks (or runs) at once
        return;
    }
    if (always) m_askAlways = false;
    Event(AgentEvent::Kind::StepStarted, s.index, s.plain);
    const Command* c = m_registry.Find(s.command);
    s.undoSteps = m_host.UndoCount();
    RunOptions ro;
    ro.background = true;
    Result r = m_registry.Run(m_host, s.command, s.params, ro);
    (void)c;
    if (!r.job.empty()) { s.job = r.job; s.state = AgentStep::State::Running; Note("Step " + std::to_string(s.index) + ": " + s.plain + " (running...)"); return; }
    FinishTool(s, std::move(r));
    if (m_state == State::Running && !m_queue.empty()) RunNextTool();   // the next step asks (or runs) at once
}

void Agent::Stop() {
    if (!Running()) return;
    if (onPlan()) {
        if (m_process) m_process->Stop();
        if (m_gate) m_gate->Reset();   // a held call is answered "not allowed" and the program is gone anyway
        const int after = m_host.UndoCount();
        m_undoSteps = m_undoAtStart >= 0 && after > m_undoAtStart ? after - m_undoAtStart : 0;
        for (AgentStep& st : m_steps) if (st.state == AgentStep::State::Running) st.state = AgentStep::State::Skipped;
        Finish(State::Stopped, "Stopped by the person.");
        return;
    }
    if (m_inFlight) { m_transport->Abort(); m_inFlight = false; }
    for (std::size_t i : m_queue) {
        AgentStep& s = m_steps[i];
        if (!s.job.empty()) { m_host.jobs().Cancel(s.job); s.job.clear(); }
        if (s.state == AgentStep::State::WaitingApproval || s.state == AgentStep::State::Running) {
            s.state = AgentStep::State::Skipped;
            Event(AgentEvent::Kind::StepSkipped, s.index, s.plain + " - not run (stopped)");
        }
    }
    m_queue.clear();
    Finish(State::Stopped, "Stopped by the person.");
}

void Agent::Finish(State s, const std::string& why) {
    if (m_inFlight) { m_transport->Abort(); m_inFlight = false; }
    if (!m_stream.text().empty()) {   // stopped while text streamed in: keep what had arrived
        if (!m_turnText.empty()) m_turnText += "\n\n";
        m_turnText += m_stream.text();
        m_stream.Reset();
    }
    m_state = s;
    if (s == State::Failed) m_error = why;
    else if (!why.empty()) m_error = why;
    m_endedAt = std::chrono::steady_clock::now();
    Event(AgentEvent::Kind::Finished, 0, std::string(s == State::Done ? "Done" : s == State::Stopped ? "Stopped" : "Failed") + (why.empty() ? std::string() : ": " + why));
    const std::string cost = numparse::FixedText(costUsd(), 3);
    Note(std::string(s == State::Done ? "Done" : s == State::Stopped ? "Stopped" : "Failed") + (why.empty() ? std::string() : ": " + why) +
         " (" + std::to_string(tokensUsed()) + " tokens, " + (onPlan() ? std::string("on your Claude plan") : std::string("about $") + cost) + ", " +
         std::to_string(m_undoSteps) + " undo steps)");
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

// ---- Progress ------------------------------------------------------------------------------------------------------

const char* AgentEventName(AgentEvent::Kind k) {
    switch (k) {
    case AgentEvent::Kind::Started: return "started";
    case AgentEvent::Kind::Request: return "request";
    case AgentEvent::Kind::Answer: return "answer";
    case AgentEvent::Kind::StepStarted: return "step started";
    case AgentEvent::Kind::StepWaiting: return "step waiting";
    case AgentEvent::Kind::StepDone: return "step done";
    case AgentEvent::Kind::StepFailed: return "step failed";
    case AgentEvent::Kind::StepSkipped: return "step skipped";
    case AgentEvent::Kind::Finished: return "finished";
    }
    return "event";
}

void Agent::Event(AgentEvent::Kind k, int step, const std::string& text) {
    AgentEvent e;
    e.kind = k;
    e.step = step;
    e.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_startedAt).count();
    e.text = text;
    m_events.push_back(std::move(e));
    if (m_events.size() > 2000) m_events.erase(m_events.begin(), m_events.begin() + 1000);   // a very long run keeps the newest
    ++m_revision;
}

std::vector<std::string> Agent::PlanItems(const std::string& text) {
    // Lines that start with a number and "." or ")" (after spaces or Markdown bold), in the order written.
    std::vector<std::string> items;
    std::size_t at = 0;
    while (at <= text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        std::size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '*')) ++i;
        const std::size_t digits = i;
        while (i < line.size() && std::isdigit((unsigned char)line[i])) ++i;
        if (i == digits || i - digits > 3 || i >= line.size() || (line[i] != '.' && line[i] != ')')) continue;
        std::string item = line.substr(i + 1);
        while (!item.empty() && (item.front() == ' ' || item.front() == '*')) item.erase(item.begin());
        while (!item.empty() && (item.back() == ' ' || item.back() == '*' || item.back() == '\r')) item.pop_back();
        if (!item.empty()) items.push_back(item.size() > 160 ? item.substr(0, 157) + "..." : item);
    }
    if (items.size() < 2) items.clear();
    return items;
}

int Agent::StepMarker(const std::string& text) {
    int best = 0;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::size_t i = at;
        while (i < end && (text[i] == ' ' || text[i] == '*' || text[i] == '#')) ++i;
        if (end - i > 5 && (text.compare(i, 5, "Step ") == 0 || text.compare(i, 5, "step ") == 0)) {
            i += 5;
            int n = 0, digits = 0;
            while (i < end && std::isdigit((unsigned char)text[i]) && digits < 3) { n = n * 10 + (text[i] - '0'); ++i; ++digits; }
            if (digits > 0) best = std::max(best, n);
        }
        at = end + 1;
    }
    return best;
}

AgentProgress Agent::progress() const {
    AgentProgress p;
    p.plan = PlanItems(m_plan);
    const bool over = !Running() && m_state != State::Idle;
    if (!p.plan.empty()) {
        const int n = (int)p.plan.size();
        if (m_state == State::Done) p.planDone = n;
        else if (m_planMarker > 0) { p.planCurrent = std::min(m_planMarker, n); p.planDone = p.planCurrent - 1; }
    }
    for (const AgentStep& s : m_steps) {
        ++p.stepsTotal;
        if (s.state == AgentStep::State::Done || s.state == AgentStep::State::Failed || s.state == AgentStep::State::Skipped) ++p.stepsDone;
    }
    p.requests = m_requests;
    p.tokens = tokensUsed();
    p.costUsd = costUsd();
    p.onPlan = onPlan();
    if (m_startedAt != std::chrono::steady_clock::time_point{}) {
        const auto end = over && m_endedAt != std::chrono::steady_clock::time_point{} ? m_endedAt : std::chrono::steady_clock::now();
        p.seconds = std::chrono::duration<double>(end - m_startedAt).count();
    }
    switch (m_state) {
    case State::Thinking: p.current = onPlan() ? "Claude Code is working" : "Waiting for Claude (request " + std::to_string(m_requests) + ")"; break;
    case State::WaitingApproval:
        if (const AgentStep* w = WaitingStep()) p.current = "Waiting for your approval: " + w->plain;
        else p.current = "Waiting for your approval";
        break;
    case State::Running:
        if (!m_queue.empty()) {
            const AgentStep& s = m_steps[m_queue.front()];
            p.current = s.plain;
            if (!s.job.empty()) if (const JobInfo* j = m_host.jobs().Find(s.job)) {
                if (j->total > 0.0) p.fraction = std::min(1.0, std::max(0.0, j->progress / j->total));
                if (!j->message.empty()) p.current += " - " + j->message;
            }
        } else {
            p.current = onPlan() ? "Claude Code is working" : "Working";
        }
        break;
    default: p.current = StateName(m_state); break;
    }
    return p;
}

int Agent::StripThinking(json::Value& messages) {
    if (!messages.IsArray()) return 0;
    int n = 0;
    for (json::Value& m : messages.array) {
        json::Value* content = nullptr;
        for (auto& kv : m.object) if (kv.first == "content") content = &kv.second;
        if (!content || !content->IsArray()) continue;
        std::vector<json::Value> kept;
        for (json::Value& b : content->array) {
            const json::Value* t = b.Get("type");
            if (t && t->IsString() && (t->string == "thinking" || t->string == "redacted_thinking")) { ++n; continue; }
            kept.push_back(std::move(b));
        }
        if (kept.empty() && !content->array.empty())
            kept.push_back(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str("(earlier reasoning removed)")));
        content->array = std::move(kept);
    }
    return n;
}

bool Agent::ContextEditingForModel(const std::string& model) { return !StartsWithAny(model, {"claude-3"}); }

} // namespace okay::automation
