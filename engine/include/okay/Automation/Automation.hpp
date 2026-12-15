#pragma once
// Automation: the engine's one table of commands that an outside program (a test script, the okay command line, an AI
// agent through MCP) runs to operate the engine and the editor. Design note: docs/engine/automation.md.
//
//   Registry   every command, by name ("scene.create_object"), with its summary, its parameters (written out as JSON
//              Schema for MCP's tools/list), what it returns, what can go wrong, and how it may run (Flags).
//   Host       where commands act: the scene, the project folder, the editor's undo and Play. The okay command line's
//              headless host and the running editor are both an EditorHost (editor/AutomationEditor.hpp) around the
//              editor's own EditorState, so a command behaves the same in both.
//   Call       runs a command: unknown names, parameters that do not fit the schema, play-mode refusals, engine errors
//              and C++ exceptions all come back as a structured Error, never as a throw. A command that changes the
//              scene is ONE step of the host's undo history (Host::BeginEdit / EndEdit around the handler).
//
// Commands are written next to the system they drive and handed over with AddProvider(system, fn) (the engine's own
// providers are in Automation.cpp's list), so a new engine feature becomes reachable by adding its commands where its
// code lives; MCP (Mcp.hpp), `okay automation` and the tests pick them up from here. Nothing in this header needs
// <thread> or <mutex> (CLAUDE.md rule 21a): the registry is filled and used on one thread.
//
// Written for this engine from the JSON Schema core vocabulary (draft 2020-12: type, properties, required, enum,
// items, default, description) and the Model Context Protocol's tool shape (name, description, inputSchema); no code
// from another project.
#include "okay/Core/Json.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay {
struct Color;
class Image;
class Scene;
namespace testing { struct SceneRenderOptions; }
class GameObject;
class PropertyValue;
namespace vs { class VsValue; }
}

namespace okay::automation {

/// What a parameter holds. Vec3 is {"x":..,"y":..,"z":..} or [x, y, z]; Object is a JSON object; Any is anything.
enum class ParamType : std::uint8_t { String, Number, Integer, Boolean, Vec3, Object, Array, Any };
const char* ParamTypeName(ParamType t);

struct Param {
    std::string name;
    ParamType type = ParamType::String;
    std::string description;
    bool required = false;
    std::vector<std::string> options;   ///< String: the only values allowed (written as "enum")
    json::Value defaultValue;           ///< what a left-out optional parameter means (shown in the schema; Null = none)
};

/// How a command may run.
namespace flag {
enum : unsigned {
    Mutates = 1u << 0,       ///< changes the scene, the project or the editor
    Undoable = 1u << 1,      ///< its change is one step of the host's undo history (implies Mutates)
    NeedsEditor = 1u << 2,   ///< only a host with the editor's state (EditorHost) can run it
    NeedsPlay = 1u << 3,     ///< only while the game is playing
    AllowInPlay = 1u << 4,   ///< a Mutates command that may run while playing (it acts on the running game)
    Slow = 1u << 5,          ///< may take seconds or minutes (a build, a long play run)
};
}

/// The error codes a command can answer with (Error::code).
namespace code {
inline constexpr const char* UnknownCommand = "unknown_command";
inline constexpr const char* InvalidParams = "invalid_params";
inline constexpr const char* NotFound = "not_found";          ///< an object, component, file or name does not exist
inline constexpr const char* Ambiguous = "ambiguous";         ///< a name matched several objects
inline constexpr const char* Refused = "refused";             ///< not now (Play is running, read-only, nothing to undo)
inline constexpr const char* Unavailable = "unavailable";     ///< this host cannot do it (no editor, no project)
inline constexpr const char* Failed = "failed";               ///< the engine tried and reported a problem
inline constexpr const char* NeedsUi = "needs_ui";            ///< it opens a dialog a person must answer (details name a parameter that does it without one, when there is)
inline constexpr const char* Internal = "internal";           ///< a C++ exception escaped the handler
inline constexpr const char* Cancelled = "cancelled";         ///< a long command (a job) was stopped before it finished
}

struct Error {
    std::string code;
    std::string message;   ///< one plain sentence
    json::Value details;   ///< more, when there is more (Null = none)
};

/// A picture a command made, for MCP image content (base64 of the file bytes).
struct Attachment {
    std::string mimeType;   ///< "image/png"
    std::string base64;
};

struct Result {
    bool ok = true;
    json::Value data;                    ///< the answer (an object for every command)
    Error error;                         ///< set when !ok
    std::vector<Attachment> attachments;
    std::string job;                     ///< set when the command went on as a job (JobTable): its id; data says {job, state}

    static Result Ok(json::Value data = json::Value::Obj());
    static Result Fail(std::string code, std::string message, json::Value details = json::Value());
    /// {"ok":true,"data":...} or {"ok":false,"error":{"code","message","details"}}: the one JSON form every host prints.
    json::Value ToJson() const;
};

class Host;

/// A long command's state, as job.status reports it and MCP's progress notifications carry it.
struct JobInfo {
    enum class State : std::uint8_t { Running, Done, Failed, Cancelled };
    std::string id;          ///< "job-3"
    std::string command;     ///< the command that started it
    State state = State::Running;
    double progress = 0.0;   ///< how far: goes up only
    double total = 0.0;      ///< out of this (0 = not known)
    std::string message;     ///< what it is doing now, in words
    std::vector<std::string> messages;   ///< lines it reported (the newest 200)
    bool cancelRequested = false;        ///< job.cancel or MCP notifications/cancelled asked it to stop
    std::uint64_t changes = 0;           ///< goes up whenever progress, message or state change (MCP sends a notification)
    Result result;                       ///< the command's answer once it is not Running
    /// Report progress (keeps it from going down) and, when given, a message.
    void Report(double done, double outOf = 0.0, const std::string& what = {});
    void Note(const std::string& line);   ///< add a message line (and make it the current message)
    /// {id, command, state, progress, total, message, messages} and, with `withResult` once finished, the result.
    json::Value ToJson(bool withResult = true) const;
};
const char* JobStateName(JobInfo::State s);

/// The work of a long command, done a slice at a time on the thread that runs commands (the editor's main thread,
/// between frames), so a build, a long play.step or a bake never holds a frame: Step does a few milliseconds of work, or
/// looks whether its worker (okay::EngineJobs) is finished, and returns. Cancellation: once info.cancelRequested is set
/// the job stops at its next Step (JobTable finishes it as Cancelled if it does not do so itself).
class Job {
public:
    virtual ~Job() = default;
    /// Do the next slice. Return true when finished, with info.result set (Result::Ok / Fail).
    virtual bool Step(Host& host, JobInfo& info) = 0;
    /// Asked to stop: stop any worker (the next Step should then finish).
    virtual void Cancel() {}
};

/// The long commands of one host. Commands start jobs through Call::StartJob; whoever runs commands pumps the table
/// (McpServer::Pump, the AI agent, the editor's frame). Finished jobs are kept (the newest 32) for job.status.
class JobTable {
public:
    JobTable();
    ~JobTable();
    JobTable(const JobTable&) = delete;
    JobTable& operator=(const JobTable&) = delete;
    /// Register a job; returns its id.
    std::string Start(const std::string& command, std::unique_ptr<Job> job);
    JobInfo* Find(const std::string& id);
    const JobInfo* Find(const std::string& id) const;
    /// Ask a running job to stop. False when there is no such job or it already finished.
    bool Cancel(const std::string& id);
    /// Run slices of the running jobs for about `budgetMs` (every running job gets at least one Step). Returns how many
    /// are still running.
    int Pump(Host& host, double budgetMs);
    /// Run one job to its end (a host with no frame to protect: okay automation call, a test). Its result.
    Result RunToEnd(Host& host, const std::string& id);
    int Running() const;
    std::vector<const JobInfo*> List() const;

private:
    struct Entry;
    std::vector<std::unique_ptr<Entry>> m_jobs;
    int m_next = 1;
    bool StepOne(Host& host, Entry& e);
};

/// How Registry::Run may run a command.
struct RunOptions {
    /// A long command may go on as a job: Run then answers at once with {job, state:"running"} (Result::job set) and
    /// the caller pumps host.jobs(). False: Run waits for the job and returns its result (as before jobs existed).
    bool background = false;
    /// Who asks, for the history and the stop switch: "mcp" (an outside AI client), "chat" (the editor's AI chat), "script"
    /// (script.run's automation_call), "cli" (okay automation), "editor" (a person in the editor), "" (the engine itself or
    /// a test). Commands a command runs inside itself are not recorded again.
    std::string caller;
};

/// One command run, as automation.history gives it.
struct HistoryEntry {
    double time = 0;          ///< seconds since 1970 (UTC)
    std::string caller;       ///< RunOptions::caller
    std::string command;
    std::string params;       ///< the parameters as JSON, cut to 400 characters
    bool ok = false;
    bool changes = false;     ///< a Mutates command
    std::string errorCode, error;
    double ms = 0;            ///< how long the handler took
};

/// Is `caller` an AI (an outside MCP client or the editor's chat)? Those may not lift the stop switch.
bool IsAiCaller(const std::string& caller);

/// Where commands act. EditorHost (editor/AutomationEditor.hpp) is the real one; tests make small ones.
class Host {
public:
    virtual ~Host() = default;
    /// The scene commands read and change (never null for a usable host).
    virtual Scene* scene() = 0;
    /// The open project's folder ("" when none).
    virtual std::string projectDir() const { return {}; }
    /// "editor" for the running editor, "headless" for okay mcp / okay automation, anything for a test host.
    virtual std::string kind() const { return "test"; }
    virtual bool hasEditor() const { return false; }
    virtual bool isPlaying() const { return false; }
    /// Around an Undoable command: everything the handler changes becomes ONE undo step called `name`. EndEdit gets
    /// whether the handler succeeded; a failed command records nothing it can avoid recording.
    virtual void BeginEdit(const std::string& name) { (void)name; }
    virtual void EndEdit(bool ok) { (void)ok; }
    /// The editor's Scene view camera, for viewport.screenshot's view "editor": where it is, what it looks at, and for a
    /// 2D view its orthographic half height. False when the host has no such view.
    virtual bool EditorView(float eye[3], float target[3], bool& orthographic, float& size) const {
        (void)eye; (void)target; (void)orthographic; (void)size;
        return false;
    }
    /// Move the editor's Scene view camera to look from `eye` at `target` (view.set). False when the host has no such
    /// view or cannot move it.
    virtual bool SetEditorView(const float eye[3], const float target[3]) {
        (void)eye; (void)target;
        return false;
    }
    /// viewport.screenshot's picture drawn by the host's own renderer (the running editor: OkayRenderer, what the Scene
    /// view shows: sky, water, post effects), `options.width` x `options.height`, the view in `options` (an eye and a
    /// target, or a camera). `renderer` names what drew it. False when the host has none or it failed (`why`): the
    /// command then draws with the software renderer. Runs between frames, never inside the frame's own drawing.
    virtual bool CaptureView(const testing::SceneRenderOptions& options, Image& out, std::string& renderer, std::string& why) {
        (void)options; (void)out; (void)renderer;
        why = "this host has no renderer of its own";
        return false;
    }
    /// Whether script.run may run code here. The running editor answers its "Allow scripts from Automation" option
    /// (View > Automation Link); a host an agent started itself (okay mcp --headless) allows it.
    virtual bool ScriptsAllowed() const { return true; }
    /// script.run ran `lines` lines of `language` here: the editor writes a notice line in its Console.
    virtual void NoteScriptRun(const std::string& language, int lines) { (void)language; (void)lines; }
    /// How many steps the host's undo history holds now (-1 when it has none). The AI agent counts the steps of a run
    /// with it, so the whole run can be undone together.
    virtual int UndoCount() const { return -1; }
    /// An Undoable command wrote an asset file (a material, a timeline): the editor ties it to the command's undo step
    /// (EditorState::AttachUndoFiles), so Undo puts the old text back (or removes a file that was new).
    virtual void RecordFileEdit(const std::string& path, bool hadBefore, const std::string& before, const std::string& after) {
        (void)path; (void)hadBefore; (void)before; (void)after;
    }
    /// The long commands running here (job.status, MCP progress).
    JobTable& jobs() { return m_jobs; }

private:
    JobTable m_jobs;
};

/// What a handler gets: the host and the checked parameters, with readers that fill in the schema's defaults.
class Call {
public:
    Call(Host& host, const json::Value& params) : m_host(host), m_params(params) {}
    Host& host() const { return m_host; }
    Scene& scene() const;   ///< host().scene(); Registry::Run refuses a host without one before a handler runs
    const json::Value& params() const { return m_params; }
    bool Has(const char* name) const;   ///< given and not null
    const json::Value* Get(const char* name) const;
    std::string Str(const char* name, const std::string& def = {}) const;
    double Num(const char* name, double def = 0.0) const;
    long long Int(const char* name, long long def = 0) const;
    bool Bool(const char* name, bool def = false) const;
    /// A Vec3 parameter as three floats (def when absent). JSON of either form ({x,y,z} or [x,y,z]).
    void Vec(const char* name, float out[3], float dx = 0, float dy = 0, float dz = 0) const;

    /// Go on as a job (a long command): with RunOptions::background the answer is {job, state:"running", ...`info`} at
    /// once; otherwise the job runs to its end here and its result is the answer. Registry::Run sets the mode.
    Result StartJob(std::unique_ptr<Job> job, json::Value info = json::Value());
    /// The command being run ("" outside Registry::Run) and whether it may go on in the background.
    const std::string& command() const { return m_command; }
    bool background() const { return m_background; }
    void SetRun(const std::string& command, bool background, const std::string& caller = {}) {
        m_command = command; m_background = background; m_caller = caller;
    }
    /// Who asked (RunOptions::caller): "mcp", "chat", "script", "cli", "editor" or "".
    const std::string& caller() const { return m_caller; }

private:
    Host& m_host;
    const json::Value& m_params;
    std::string m_command;
    bool m_background = false;
    std::string m_caller;
};

using Handler = std::function<Result(Call&)>;

struct Command {
    std::string name;      ///< "namespace.verb_object": lower case, digits, '_' and one or more '.'
    std::string summary;   ///< one plain sentence: what it does and which engine system does it
    std::vector<Param> params;
    std::string result;    ///< the shape of Result::data, in words ("{id, name, path}")
    std::vector<std::string> errors;   ///< error codes it can answer with besides the general ones
    unsigned flags = 0;
    std::string undoName;  ///< the undo step's name ("" = the command's summary is not used: the scene change names it)
    Handler handler;
    std::string aliasOf;   ///< set on an alias: the command it runs (Registry::AddAlias)
};

class Registry {
public:
    /// Add a command. False (nothing added) for a name already taken (also as an MCP tool name, '.' read as '_'), a
    /// malformed name, a missing handler, or two parameters with one name.
    Registry();
    bool Add(Command c);
    /// `alias` runs `target` (same parameters, flags and handler); its summary says so. For two names of one action
    /// (an op of a menu item that a richer hand-written command already does): one handler, never two copies. False when
    /// `target` does not exist or `alias` is taken.
    bool AddAlias(const std::string& alias, const std::string& target);
    const Command* Find(const std::string& name) const;
    /// Every command, sorted by name; `prefix` ("scene.") keeps those that start with it.
    std::vector<const Command*> List(const std::string& prefix = {}) const;
    std::size_t Size() const { return m_commands.size(); }

    /// Run `name` with `params` (an object, or null for none) on `host`. Never throws. A long command started as a job
    /// is waited for unless `options.background` (then Result::job names it).
    Result Run(Host& host, const std::string& name, const json::Value& params, const RunOptions& options = {}) const;

    /// The command as data: name, summary, flags, parameters, inputSchema (JSON Schema), result, errors.
    static json::Value Describe(const Command& c);
    /// The command's parameters as a JSON Schema object ({"type":"object","properties":...,"required":[...]}).
    static json::Value InputSchema(const Command& c);
    /// Check `params` against the command's parameters; "" when they fit, else what is wrong (unknown name, missing
    /// required one, wrong type, a value not among the options).
    static std::string Validate(const Command& c, const json::Value& params);

    /// What a language model is told about the world these commands build in (units, axes, the shapes with their
    /// sizes, the build - check - look - fix loop): the Agent's system prompt and the MCP server's instructions carry
    /// it. The text is written by whoever knows the world (EngineRegistrySummary, handed over when the engine's
    /// commands are added), read when asked for, so it lists the commands the table has then. "" for a table that was
    /// given none (a hand-made table in a test): the Agent and the MCP server then say nothing about the world, and
    /// their code does not need the engine registry, the scene or the meshes to link.
    using WorldNotesFn = std::string (*)(const Registry&);
    void SetWorldNotes(WorldNotesFn fn) { m_worldNotes = fn; }
    std::string WorldNotes() const { return m_worldNotes ? m_worldNotes(*this) : std::string(); }

    /// The newest `max` runs, oldest first (the newest 1,000 are kept in memory). Changing runs of a host with a project
    /// are also written, one JSON line each, to <project>/.okaylogs/automation.jsonl (kept under 2 MB: the older half moves
    /// to automation.1.jsonl).
    std::vector<HistoryEntry> History(std::size_t max = 100) const;
    /// The stop switch (automation.stop / automation.resume, the AI panel's Stop all). While stopped, every command that
    /// changes something is refused with code "refused"; looking still works. `by` and `why` are said in the refusal.
    void SetStopped(bool stopped, const std::string& by = {}, const std::string& why = {});
    bool Stopped() const;

private:
    struct Audit;
    std::vector<Command> m_commands;
    WorldNotesFn m_worldNotes = nullptr;
    std::shared_ptr<Audit> m_audit;   ///< shared by copies of the table, so a copy cannot hide a run or lift a stop
    void Record(Host& host, const RunOptions& options, const Command& c, const json::Value& params, const Result& r,
                double ms) const;
};

/// A system hands over the function that adds its commands. Called once, the first time Commands() is used after it;
/// handing the same function over twice keeps one.
void AddProvider(const char* system, void (*fn)(Registry&));
/// The process's command table: the engine's providers (Automation.cpp) and every AddProvider so far.
Registry& Commands();

// ---- Helpers the command files share (EngineCommands.cpp, editor/Automation*.cpp, tools/okay-cli/AutomationCli.cpp) ---
/// A parameter; one with fixed choices (a String); one with a default.
Param Arg(const char* name, ParamType type, const char* description, bool required = false);
Param ArgChoice(const char* name, std::vector<std::string> options, const char* description, const char* def);
Param ArgDefault(const char* name, ParamType type, const char* description, json::Value def);
Command MakeCommand(const char* name, const char* summary, std::vector<Param> params, const char* result, unsigned flags,
                    Handler handler, std::vector<std::string> errors = {});
/// The failure an Error describes (from FindObject and the like).
Result Fail(const Error& e);
/// Write an asset text file for an Undoable command: its old text (if any) and the new one are handed to
/// Host::RecordFileEdit, so the command's undo step puts the file back. False with `error` when it cannot be written.
bool WriteAssetText(Call& c, const std::string& path, const std::string& text, std::string* error = nullptr);
/// A whole text file (UTF-8 path). False when it cannot be read.
bool ReadAssetText(const std::string& path, std::string& out);
/// A file a command names, inside the project when it is not found as given: as given when it exists (or there is no
/// project), else <project>/<name>, else <project>/Assets/<name>; for a name found nowhere, `fallbackInAssets` gives the
/// path it would have inside Assets (a file to create; absolute paths stay as they are), else it is returned as given.
std::string ProjectPath(const std::string& projectDir, const std::string& given, bool fallbackInAssets = true);

/// The object a parameter names: its GUID, else a hierarchy path ("Level/Door"), else a unique name. Null with `error`
/// (not_found / ambiguous) when there is none or several.
GameObject* FindObject(Scene& scene, const std::string& ref, Error& error);
/// {id (GUID), name, path, active, components: [type names]}; with `deep` also transform and children ids.
json::Value ObjectSummary(const GameObject& go, bool deep = false);
json::Value Vec3Json(float x, float y, float z);
/// A colour parameter: "#rrggbb" / "#rrggbbaa", [r, g, b(, a)] or {r, g, b(, a)} with parts from 0 to 1 (WorldCommands.cpp).
bool ReadColor(const json::Value& v, Color& out);
/// A colour as "#rrggbb".
json::Value ColorJson(const Color& c);
/// Read {x, y, z} or [x, y, z]: false unless all three are numbers that are finite as floats.
bool JsonToVec3(const json::Value& v, float out[3]);

/// Script values <-> JSON (EngineCommands.cpp): numbers, true/false, text, {x,y,z} (Vec3), {r,g,b,a} (Color),
/// {"object": id|path|name} (a GameObject), arrays and other objects (maps).
json::Value ScriptValueToJson(const vs::VsValue& v);
bool JsonToScriptValue(Scene& scene, const json::Value& j, vs::VsValue& out, std::string& error);
/// A property value as JSON (vectors as {x,y,z(,w)}, colours as {r,g,b,a}, an enum as its option name), and a JSON value
/// in the property text form PropertyValue::FromString reads (false for a value with no such form).
json::Value PropertyToJson(const PropertyValue& v);
bool JsonToPropertyText(const json::Value& j, std::string& out);

/// The engine log's last lines, kept for log.read: InstallLogRing chains onto Log::sink (the sink that was there still
/// gets every line). Lines are numbered from 1 so a reader can ask only for what came after. Safe from any thread.
struct LogLine { std::uint64_t seq = 0; int level = 0; std::string text; };
void InstallLogRing(std::size_t keep = 2000);
bool LogRingInstalled();
std::vector<LogLine> LogSince(std::uint64_t after, std::size_t max, int minLevel);

} // namespace okay::automation
