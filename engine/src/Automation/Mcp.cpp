// Automation over MCP (okay/Automation/Mcp.hpp). Written from the JSON-RPC 2.0 specification (message objects, error
// codes -32700 / -32600 / -32601 / -32602 / -32603, batches) and the Model Context Protocol specification (initialize and
// version negotiation, ping, tools/list, tools/call results with content, structuredContent and isError; progress
// notifications with a progressToken; notifications/cancelled; resources/list and resources/read with the -32002 "not
// found" error; prompts/list and prompts/get with arguments). Our own code.
#include "okay/Automation/Mcp.hpp"

#include "okay/Automation/Agent.hpp"   // ApprovalGate, Agent::Describe

#include <algorithm>
#include <exception>
#include <istream>
#include <ostream>
#include <utility>

namespace okay::automation {

namespace {

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;
constexpr int kResourceNotFound = -32002;   // MCP: resources/read of a URI the server does not have

const char* const kVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
constexpr int kVersionCount = (int)(sizeof kVersions / sizeof kVersions[0]);

json::Value RpcError(const json::Value& id, int code, const std::string& message) {
    json::Value e = json::Value::Obj();
    e.Set("code", json::Value::Num(code));
    e.Set("message", json::Value::Str(message));
    json::Value r = json::Value::Obj();
    r.Set("jsonrpc", json::Value::Str("2.0"));
    r.Set("id", id);
    r.Set("error", std::move(e));
    return r;
}

json::Value RpcResult(const json::Value& id, json::Value result) {
    json::Value r = json::Value::Obj();
    r.Set("jsonrpc", json::Value::Str("2.0"));
    r.Set("id", id);
    r.Set("result", std::move(result));
    return r;
}

} // namespace

McpServer::McpServer(const Registry& registry, Host& host, McpOptions options)
    : m_registry(registry), m_host(host), m_opt(std::move(options)) {
    if (m_opt.serverVersion.empty()) m_opt.serverVersion = "dev";
}

const char* const* McpServer::SupportedVersions(int* count) {
    if (count) *count = kVersionCount;
    return kVersions;
}

std::string McpServer::ToolName(const std::string& command) {
    std::string n = command;
    for (char& c : n) if (c == '.') c = '_';
    return n;
}

const Command* McpServer::FindTool(const std::string& tool) const {
    for (const Command* c : m_registry.List()) if (ToolName(c->name) == tool) return c;
    return nullptr;
}

json::Value McpServer::ToolsList() const {
    json::Value tools = json::Value::Arr();
    for (const Command* c : m_registry.List()) {
        // The AI chat's run lists only the tools its settings offer (chat only / look only / tool groups): a shorter
        // tool list is fewer tokens on every one of Claude Code's requests.
        if (m_gate && !m_gate->Offers(*c, m_sessionTag)) continue;
        json::Value t = json::Value::Obj();
        t.Set("name", json::Value::Str(ToolName(c->name)));
        t.Set("title", json::Value::Str(c->name));
        std::string desc = c->summary;
        if (!c->result.empty()) desc += " Returns " + c->result + ".";
        if (c->flags & flag::Undoable) desc += " One undo step (undo.undo takes it back).";
        if (c->flags & flag::NeedsEditor) desc += " Needs the editor's state.";
        if (c->flags & flag::NeedsPlay) desc += " Only while playing.";
        t.Set("description", json::Value::Str(desc));
        t.Set("inputSchema", Registry::InputSchema(*c));
        json::Value ann = json::Value::Obj();
        ann.Set("title", json::Value::Str(c->name));
        ann.Set("readOnlyHint", json::Value::Boolean(!(c->flags & flag::Mutates)));
        ann.Set("destructiveHint", json::Value::Boolean((c->flags & flag::Mutates) && !(c->flags & flag::Undoable)));
        ann.Set("openWorldHint", json::Value::Boolean(false));
        t.Set("annotations", std::move(ann));
        tools.Push(std::move(t));
    }
    return json::Value::Obj().Set("tools", std::move(tools));
}

json::Value ToolResultJson(const Result& r) {
    // The result twice, as MCP asks of a tool with structured output: as structuredContent (an object) and as text
    // for clients that only read content. A command's own failure is a tool result with isError, not a JSON-RPC error,
    // so the agent sees the message and can correct itself.
    const json::Value structured = r.ToJson();
    json::Value content = json::Value::Arr();
    content.Push(json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(json::Write(structured))));
    for (const Attachment& a : r.attachments)
        content.Push(json::Value::Obj().Set("type", json::Value::Str("image"))
                         .Set("data", json::Value::Str(a.base64)).Set("mimeType", json::Value::Str(a.mimeType)));
    json::Value out = json::Value::Obj();
    out.Set("content", std::move(content));
    out.Set("structuredContent", structured);
    out.Set("isError", json::Value::Boolean(!r.ok));
    return out;
}

namespace {
/// A call held for the person's decision (ApprovalGate): it waits, then runs the command (following its own job, if it
/// becomes one) or answers that the person did not allow it.
class ApprovalJob : public Job {
public:
    ApprovalJob(const Registry& r, ApprovalGate& g, std::string command, json::Value params)
        : m_r(r), m_g(g), m_command(std::move(command)), m_params(std::move(params)) {
        m_id = m_g.Request(m_command, m_params, Agent::Describe(m_r, m_command, m_params));
    }
    bool Step(Host& host, JobInfo& info) override {
        if (!m_inner.empty()) {
            const JobInfo* j = host.jobs().Find(m_inner);
            if (!j) { info.result = Result::Fail(code::Internal, "The job was lost."); return true; }
            if (info.cancelRequested) host.jobs().Cancel(m_inner);
            info.Report(j->progress, j->total, j->message);
            if (j->state == JobInfo::State::Running) return false;
            info.result = j->result;
            return true;
        }
        if (info.cancelRequested) { m_g.Decide(m_id, false); info.result = Result::Fail(code::Cancelled, "Cancelled before the person decided."); return true; }
        const int d = m_g.Decision(m_id);
        if (d == 0) { info.Report(0, 0, "Waiting for the person to allow it"); return false; }
        if (d < 0) { info.result = Result::Fail(code::Refused, "The person did not allow this step."); return true; }
        RunOptions ro;
        ro.background = true;
        ro.caller = "mcp";
        Result r = m_r.Run(host, m_command, m_params, ro);
        if (r.job.empty()) { info.result = std::move(r); return true; }
        m_inner = r.job;
        return false;
    }

private:
    const Registry& m_r;
    ApprovalGate& m_g;
    std::string m_command;
    json::Value m_params;
    int m_id = 0;
    std::string m_inner;
};
} // namespace

json::Value McpServer::ToolsCall(const json::Value& params, std::string& rpcError, int& rpcCode, Result* deferred, bool background) const {
    const json::Value* name = params.Get("name");
    if (!name || !name->IsString()) { rpcCode = kInvalidParams; rpcError = "tools/call needs a tool name"; return {}; }
    const Command* c = FindTool(name->string);
    if (!c) { rpcCode = kInvalidParams; rpcError = "Unknown tool: " + name->string; return {}; }
    json::Value args;
    if (const json::Value* a = params.Get("arguments")) args = *a;
    if (m_gate && !m_gate->Offers(*c, m_sessionTag))
        return ToolResultJson(Result::Fail(code::Refused, "This chat's settings do not allow " + c->name + " (Connect to Claude > Settings > Tools)."));
    if (m_gate && deferred && background && m_gate->Needs(*c, m_sessionTag)) {
        // Held for the person (the AI Agent panel shows it). Wrong parameters are refused at once, not asked about.
        const std::string bad = Registry::Validate(*c, args);
        if (bad.empty()) {
            Result r = Result::Ok();
            r.job = m_host.jobs().Start(c->name, std::make_unique<ApprovalJob>(m_registry, *m_gate, c->name, args));
            *deferred = r;
            return {};
        }
    }
    RunOptions ro;
    ro.background = background;
    ro.caller = "mcp";
    const Result r = m_registry.Run(m_host, c->name, args, ro);
    if (!r.job.empty() && deferred) { *deferred = r; return {}; }   // answered by Pump when the job ends
    return ToolResultJson(r);
}

// ---- Resources and prompts -----------------------------------------------------------------------------------------

namespace {

struct ResourceDef { const char* uri; const char* name; const char* title; const char* description; const char* mime; const char* command; };
const ResourceDef kResources[] = {
    {"okay://scene/hierarchy", "scene-hierarchy", "Open scene", "The open scene's objects as a tree (ids, names, paths, components, transforms), as scene.hierarchy with deep true.", "application/json", "scene.hierarchy"},
    {"okay://scene/problems", "scene-problems", "Scene problems", "What the Problems panel finds in the open scene and its visual script graphs (scene.validate).", "application/json", "scene.validate"},
    {"okay://project/files", "project-files", "Project files", "Every asset of the open project with its type (asset.list).", "application/json", "asset.list"},
    {"okay://console/log", "console-log", "Console log", "The newest lines of the engine log: errors, warnings and script prints (log.read).", "application/json", "log.read"},
    {"okay://commands", "command-reference", "Command reference", "Every automation command with its parameters and what it returns, as Markdown.", "text/markdown", ""},
    {"okay://model/guide", "modeling-guide", "Modeling guide", "How to model here in few calls: directions and units, faces and pick rules, and the build, inspect, fix, change order (model.guide).", "application/json", "model.guide"},
};

struct PromptArg { const char* name; const char* description; bool required; };
struct PromptDef { const char* name; const char* title; const char* description; std::vector<PromptArg> args; const char* text; };
const std::vector<PromptDef>& Prompts() {
    static const std::vector<PromptDef> v = {
        {"build_level", "Build a level from a description", "Plan and build a level in the open scene from a description, one undoable step at a time.",
         {{"description", "What the level should be: its layout, mood, gameplay.", true}, {"style", "A look to aim for (low poly, cartoon, realistic ...).", false}},
         "Build a level in the open OkaySpace scene: {description}{style}\n\n"
         "First read the scene (world_objects) and write a short numbered plan with sizes in metres. Then build it in few calls: "
         "world_place for many things at once (kind, position, rotation, scale, color, onGround), terrain_stroke and world_scatter for land and "
         "plants, scene_environment for sky, fog and light, component_set for details. Every call is one undo step. Then check and look: "
         "world_check (world_fix settles floating and sunk things), viewport_screenshot with frame scene from side top and side corner. Fix what "
         "is wrong and look again until the check is clean and the pictures look right. Finish with a short summary of what you made."},
        {"fix_validation", "Fix the scene's problems", "Find what the Problems panel reports for the open scene and fix each one.", {},
         "Run scene_validate on the open OkaySpace scene (or read okay://scene/problems). For each problem, find its cause with scene_find, "
         "object_inspect and component_get, fix it with the smallest change (component_set, object_delete, vs_* for graph problems), and run "
         "scene_validate again until nothing is left. Do not delete anything you are not sure about: say so instead. End with what you fixed."},
        {"playtest", "Play-test the scene", "Start Play, drive the game with input for a while and report what happened.",
         {{"goal", "What to try (reach the door, jump on the platforms ...).", true}},
         "Play-test the open OkaySpace scene: {goal}\n\nStart Play (play_start), drive it with play_step (keys, frames), read the state with "
         "object_inspect, physics_bodies and log_read, take a viewport_screenshot where it helps, then play_stop. Report what worked, what did "
         "not, and any errors from the log."},
        {"modeling", "Make a model", "Make a 3D model in few calls: build it from a recipe, inspect it, fix what is safe, change single features, inspect again.",
         {{"what", "What to make, with its real size if known (a dining chair 0.9 m high ...).", true}},
         "Make this model in the open OkaySpace scene: {what}\n\n"
         "Work in few calls with short answers (read okay://model/guide once if unsure). 1. Build it in one call: model_recipe_make with a part "
         "graph (each part: name, shape, size in metres, at from the model's foot, color; +y up, +z forward), or model_template_make / "
         "model_character_make when a template or body plan fits. 2. model_inspect with as (the real thing's kind) and the budget: it answers the "
         "score and the three worst problems with where and the fix. 3. model_fix for the safe fixes (one undo step). 4. Change what is still "
         "wrong one feature at a time (model_recipe_edit, model_part_edit), never rebuilding the whole model, and model_inspect again. "
         "5. model_views with sides front and cells 24 only when the numbers do not tell you enough. Stop when model_inspect has no broken or "
         "off problems, and say the final score and what is left."},
        {"tidy_hierarchy", "Tidy the hierarchy", "Group and rename the open scene's objects so the Hierarchy reads well.", {},
         "Tidy the open OkaySpace scene's Hierarchy: read it (scene_hierarchy), group related objects under clearly named empty parents "
         "(object_create kind empty, object_reparent keepWorld true), give unclear names plain ones (object_rename), and change nothing else. "
         "Each change is one undo step. End with the new top-level layout."},
    };
    return v;
}

std::string Fill(std::string text, const std::string& key, const std::string& value) {
    const std::string k = "{" + key + "}";
    for (std::size_t at = text.find(k); at != std::string::npos; at = text.find(k, at + value.size())) text.replace(at, k.size(), value);
    return text;
}

} // namespace

json::Value McpServer::ResourcesList() const {
    json::Value list = json::Value::Arr();
    for (const ResourceDef& d : kResources) {
        if (*d.command && !m_registry.Find(d.command)) continue;   // a host without that command does not offer it
        list.Push(json::Value::Obj().Set("uri", json::Value::Str(d.uri)).Set("name", json::Value::Str(d.name)).Set("title", json::Value::Str(d.title))
                      .Set("description", json::Value::Str(d.description)).Set("mimeType", json::Value::Str(d.mime)));
    }
    return json::Value::Obj().Set("resources", std::move(list));
}

json::Value McpServer::ResourcesRead(const json::Value& params, std::string& rpcError, int& rpcCode) const {
    const json::Value* uri = params.Get("uri");
    if (!uri || !uri->IsString()) { rpcCode = kInvalidParams; rpcError = "resources/read needs a uri"; return {}; }
    const ResourceDef* d = nullptr;
    for (const ResourceDef& k : kResources) if (uri->string == k.uri && (!*k.command || m_registry.Find(k.command))) d = &k;
    if (!d) { rpcCode = kResourceNotFound; rpcError = "Resource not found: " + uri->string; return {}; }
    std::string text;
    if (!*d->command) {
        // The command reference: what automation.describe gives, as Markdown, one section per command.
        text = "# OkaySpace automation commands\n\nTool names are these names with '.' as '_'.\n";
        for (const Command* c : m_registry.List()) {
            if (!c->aliasOf.empty()) continue;
            text += "\n## " + c->name + "\n" + c->summary + "\n";
            for (const Param& p : c->params) {
                text += "- `" + p.name + "` (" + ParamTypeName(p.type) + (p.required ? ", required" : "") + ")";
                if (!p.description.empty()) text += ": " + p.description;
                if (!p.options.empty()) { text += " One of:"; for (const auto& o : p.options) text += " " + o; text += "."; }
                text += "\n";
            }
            if (!c->result.empty()) text += "Returns " + c->result + ".\n";
        }
    } else {
        json::Value args = json::Value::Obj();
        if (std::string(d->command) == "scene.hierarchy") args.Set("deep", json::Value::Boolean(true));
        RunOptions ro;
        ro.caller = "mcp";
        const Result r = m_registry.Run(m_host, d->command, args, ro);
        text = json::Write(r.ToJson());
    }
    json::Value item = json::Value::Obj().Set("uri", json::Value::Str(d->uri)).Set("mimeType", json::Value::Str(d->mime)).Set("text", json::Value::Str(text));
    return json::Value::Obj().Set("contents", json::Value::Arr().Push(std::move(item)));
}

json::Value McpServer::PromptsList() const {
    json::Value list = json::Value::Arr();
    for (const PromptDef& p : Prompts()) {
        json::Value args = json::Value::Arr();
        for (const PromptArg& a : p.args)
            args.Push(json::Value::Obj().Set("name", json::Value::Str(a.name)).Set("description", json::Value::Str(a.description)).Set("required", json::Value::Boolean(a.required)));
        list.Push(json::Value::Obj().Set("name", json::Value::Str(p.name)).Set("title", json::Value::Str(p.title))
                      .Set("description", json::Value::Str(p.description)).Set("arguments", std::move(args)));
    }
    return json::Value::Obj().Set("prompts", std::move(list));
}

json::Value McpServer::PromptsGet(const json::Value& params, std::string& rpcError, int& rpcCode) const {
    const json::Value* name = params.Get("name");
    if (!name || !name->IsString()) { rpcCode = kInvalidParams; rpcError = "prompts/get needs a prompt name"; return {}; }
    const PromptDef* p = nullptr;
    for (const PromptDef& k : Prompts()) if (name->string == k.name) p = &k;
    if (!p) { rpcCode = kInvalidParams; rpcError = "Unknown prompt: " + name->string; return {}; }
    const json::Value* given = params.Get("arguments");
    std::string text = p->text;
    for (const PromptArg& a : p->args) {
        const json::Value* v = given && given->IsObject() ? given->Get(a.name) : nullptr;
        std::string value = v && v->IsString() ? v->string : std::string();
        if (a.required && value.empty()) { rpcCode = kInvalidParams; rpcError = std::string("The prompt ") + p->name + " needs the argument " + a.name; return {}; }
        if (std::string(a.name) == "style" && !value.empty()) value = " (look: " + value + ")";
        text = Fill(text, a.name, value);
    }
    json::Value msg = json::Value::Obj().Set("role", json::Value::Str("user"))
                          .Set("content", json::Value::Obj().Set("type", json::Value::Str("text")).Set("text", json::Value::Str(text)));
    return json::Value::Obj().Set("description", json::Value::Str(p->description)).Set("messages", json::Value::Arr().Push(std::move(msg)));
}

json::Value McpServer::HandleOne(const json::Value& msg, bool& reply, bool inBatch) {
    reply = true;
    const json::Value kNullId;
    if (!msg.IsObject()) return RpcError(kNullId, kInvalidRequest, "A JSON-RPC message must be an object");
    const json::Value* id = msg.Get("id");
    const bool hasId = id != nullptr;
    const json::Value idv = hasId ? *id : json::Value();
    if (hasId && !(id->IsString() || id->IsNumber() || id->IsNull())) return RpcError(kNullId, kInvalidRequest, "The id must be a string or a number");
    const json::Value* ver = msg.Get("jsonrpc");
    const json::Value* method = msg.Get("method");
    if (!method) {
        // A response from the client (to a request this server never sends): nothing to answer.
        if (msg.Get("result") || msg.Get("error")) { reply = false; return {}; }
        return RpcError(idv, kInvalidRequest, "The message has no method");
    }
    if (!ver || !ver->IsString() || ver->string != "2.0") return RpcError(idv, kInvalidRequest, "jsonrpc must be \"2.0\"");
    if (!method->IsString()) return RpcError(idv, kInvalidRequest, "The method must be a string");
    const json::Value* pp = msg.Get("params");
    if (pp && !pp->IsObject() && !pp->IsArray()) return RpcError(idv, kInvalidRequest, "params must be an object or an array");
    static const json::Value kEmpty = json::Value::Obj();
    const json::Value& params = (pp && pp->IsObject()) ? *pp : kEmpty;
    const std::string& m = method->string;

    if (!hasId) {   // a notification: never answered (initialized, cancelled, progress ...)
        reply = false;
        if (m == "notifications/okay/session") {   // okay mcp --session-tag: which AI agent run this connection belongs to
            if (const json::Value* t = params.Get("tag")) if (t->IsString()) m_sessionTag = t->string;
        }
        if (m == "notifications/cancelled") {
            // Stop the job of that request; its answer is then not sent (MCP: a cancelled request gets no response).
            if (const json::Value* rid = params.Get("requestId")) {
                for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
                    if (json::Write(it->id) != json::Write(*rid)) continue;
                    m_host.jobs().Cancel(it->job);
                    m_pending.erase(it);
                    break;
                }
            }
        }
        return {};
    }
    if (m == "initialize") {
        std::string want;
        if (const json::Value* v = params.Get("protocolVersion")) if (v->IsString()) want = v->string;
        m_version = kVersions[1];   // the version most clients speak today, when the client asks for one we do not know
        for (int i = 0; i < kVersionCount; ++i) if (want == kVersions[i]) m_version = want;
        m_initialized = true;
        json::Value caps = json::Value::Obj();
        caps.Set("tools", json::Value::Obj().Set("listChanged", json::Value::Boolean(false)));
        caps.Set("resources", json::Value::Obj().Set("subscribe", json::Value::Boolean(false)).Set("listChanged", json::Value::Boolean(false)));
        caps.Set("prompts", json::Value::Obj().Set("listChanged", json::Value::Boolean(false)));
        json::Value info = json::Value::Obj();
        info.Set("name", json::Value::Str(m_opt.serverName));
        info.Set("title", json::Value::Str("OkayEngine automation"));
        info.Set("version", json::Value::Str(m_opt.serverVersion));
        json::Value res = json::Value::Obj();
        res.Set("protocolVersion", json::Value::Str(m_version));
        res.Set("capabilities", std::move(caps));
        res.Set("serverInfo", std::move(info));
        // The units, shapes and build loop told to every client (the command table's world notes; none for a table
        // that was given none).
        const std::string notes = m_registry.WorldNotes();
        res.Set("instructions", json::Value::Str(m_opt.instructions.empty()
            ? std::string("Every engine and editor command of OkayEngine is a tool. Objects are named by their id (a GUID "
                          "from scene_hierarchy), a path such as Parent/Child, or a unique name. Edits are one undo step "
                          "each (undo_undo / undo_redo). automation_describe gives any command's full description. Long commands "
                          "(build_run, a long play_step, light_bake, nav_bake) report progress and can be cancelled. The resources "
                          "okay://scene/hierarchy, okay://scene/problems, okay://project/files, okay://console/log and okay://commands "
                          "describe the open project.") + (notes.empty() ? std::string() : "\n" + notes)
            : m_opt.instructions));
        return RpcResult(idv, std::move(res));
    }
    if (m == "ping") return RpcResult(idv, json::Value::Obj());
    if (m == "tools/list") return RpcResult(idv, ToolsList());
    if (m == "tools/call") {
        std::string err;
        int code = 0;
        Result deferred;
        // A long command goes on as a job; its answer is sent by Pump. (In a batch every answer must be in the batch's
        // one reply, so there it is waited for.)
        json::Value r = ToolsCall(params, err, code, &deferred, !inBatch);
        if (code) return RpcError(idv, code, err);
        if (!deferred.job.empty()) {
            Pending p;
            p.id = idv;
            p.job = deferred.job;
            if (const json::Value* meta = params.Get("_meta")) if (const json::Value* t = meta->Get("progressToken")) if (t->IsString() || t->IsNumber()) p.token = *t;
            m_pending.push_back(std::move(p));
            reply = false;
            return {};
        }
        return RpcResult(idv, std::move(r));
    }
    if (m == "resources/list") return RpcResult(idv, ResourcesList());
    if (m == "resources/templates/list") return RpcResult(idv, json::Value::Obj().Set("resourceTemplates", json::Value::Arr()));
    if (m == "prompts/list") return RpcResult(idv, PromptsList());
    if (m == "resources/read" || m == "prompts/get") {
        std::string err;
        int code = 0;
        json::Value r = m == "resources/read" ? ResourcesRead(params, err, code) : PromptsGet(params, err, code);
        if (code) return RpcError(idv, code, err);
        return RpcResult(idv, std::move(r));
    }
    return RpcError(idv, kMethodNotFound, "Unknown method: " + m);
}

std::string McpServer::Handle(const std::string& message) {
    json::Value msg;
    std::string why;
    if (!json::Parse(message, msg, &why)) return json::Write(RpcError(json::Value(), kParseError, "Parse error: " + why));
    try {
        if (msg.IsArray()) {   // a batch: every request answered in one array; an empty batch is an invalid request
            if (msg.array.empty()) return json::Write(RpcError(json::Value(), kInvalidRequest, "An empty batch"));
            json::Value all = json::Value::Arr();
            for (const json::Value& one : msg.array) {
                bool reply = false;
                json::Value r = HandleOne(one, reply, true);
                if (reply) all.Push(std::move(r));
            }
            return all.array.empty() ? std::string() : json::Write(all);
        }
        bool reply = false;
        json::Value r = HandleOne(msg, reply, false);
        return reply ? json::Write(r) : std::string();
    } catch (const std::exception& ex) {
        const json::Value* id = msg.IsObject() ? msg.Get("id") : nullptr;
        return json::Write(RpcError(id ? *id : json::Value(), kInternalError, std::string("Internal error: ") + ex.what()));
    }
}

std::vector<std::string> McpServer::Pump(double budgetMs) {
    std::vector<std::string> out;
    if (m_host.jobs().Running() > 0) m_host.jobs().Pump(m_host, budgetMs);
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        const JobInfo* j = m_host.jobs().Find(it->job);
        if (!j) {   // dropped from the table (cannot happen while it runs): answer with an error rather than never
            out.push_back(json::Write(RpcError(it->id, kInternalError, "The job " + it->job + " was lost.")));
            it = m_pending.erase(it);
            continue;
        }
        if (!it->token.IsNull() && j->changes != it->sent && j->state == JobInfo::State::Running) {
            // MCP progress: progress must increase from one notification to the next, so only a real step forward is sent.
            it->sent = j->changes;
            if (j->progress > it->lastProgress) {
                it->lastProgress = j->progress;
                json::Value p = json::Value::Obj().Set("progressToken", it->token).Set("progress", json::Value::Num(j->progress));
                if (j->total > 0.0) p.Set("total", json::Value::Num(j->total));
                if (!j->message.empty()) p.Set("message", json::Value::Str(j->message));
                out.push_back(json::Write(json::Value::Obj().Set("jsonrpc", json::Value::Str("2.0"))
                                              .Set("method", json::Value::Str("notifications/progress")).Set("params", std::move(p))));
            }
        }
        if (j->state == JobInfo::State::Running) { ++it; continue; }
        json::Value res = ToolResultJson(j->result);
        out.push_back(json::Write(RpcResult(it->id, std::move(res))));
        it = m_pending.erase(it);
    }
    return out;
}

int ServeLines(McpServer& server, const std::function<int(std::string& line, int waitMs)>& readLine, std::ostream& out) {
    auto flush = [&](const std::vector<std::string>& lines) {
        for (const std::string& l : lines) out << l << '\n';
        if (!lines.empty()) out.flush();
    };
    std::string line;
    for (;;) {
        // While jobs run, keep them going (their progress flowing) between short waits for input.
        const int got = readLine(line, server.Busy() ? 2 : -1);
        if (got < 0) break;
        if (got == 0) { flush(server.Pump(20.0)); continue; }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool blank = true;
        for (char c : line) if (c != ' ' && c != '\t') { blank = false; break; }
        if (blank) continue;
        const std::string answer = server.Handle(line);
        if (!answer.empty()) { out << answer << '\n'; out.flush(); }
        flush(server.Pump(0.0));   // a job that is already done answers at once
    }
    while (server.Busy()) flush(server.Pump(50.0));
    return 0;
}

int ServeStdio(McpServer& server, std::istream& in, std::ostream& out) {
    // A stream has no "nothing yet": each job is finished before the next line is read.
    return ServeLines(server, [&](std::string& line, int) {
        while (server.Busy()) for (const std::string& l : server.Pump(50.0)) { out << l << '\n'; out.flush(); }
        return std::getline(in, line) ? 1 : -1;
    }, out);
}

} // namespace okay::automation
