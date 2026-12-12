#pragma once
// Automation on the editor's state: the host the automation commands (okay/Automation/Automation.hpp) run in, the
// commands that need the editor (scenes, objects and the selection, undo and redo, Play and runtime testing, modeling,
// UI widgets, visual script graphs), and the editor's local automation link (okay/Automation/Link.hpp).
//
// One host for both places: `okay mcp` / `okay automation` make an EditorState with no window and wrap it in an
// EditorHost ("headless"); the running editor wraps its own EditorState ("editor"), so an agent works on exactly what
// the person sees and every edit lands in the editor's own Undo history. ImGui-free, so it is tested headless
// (tests/test_automation.cpp). Our own code.
#include "EditorState.hpp"
#include "okay/Automation/Agent.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Modeling/Bake.hpp"
#include "okay/Modeling/Guided.hpp"
#include "okay/Modeling/ModelViews.hpp"

#include <functional>
#include <memory>
#include <string>

namespace oked::automation {

class EditorHost : public okay::automation::Host {
public:
    explicit EditorHost(okay::editor::EditorState& ed, std::string kind = "editor") : m_ed(ed), m_kind(std::move(kind)) {}
    okay::editor::EditorState& ed() { return m_ed; }

    okay::Scene* scene() override { return &m_ed.scene(); }
    std::string projectDir() const override { return m_ed.projectDir(); }
    std::string kind() const override { return m_kind; }
    bool hasEditor() const override { return true; }
    bool isPlaying() const override { return m_ed.isPlaying(); }
    /// The editor's own undo: PushUndo opens the step, CommitUndo closes it, so one command is one entry in Edit > Undo.
    void BeginEdit(const std::string& name) override;
    void EndEdit(bool ok) override;
    bool EditorView(float eye[3], float target[3], bool& orthographic, float& size) const override;
    /// view.set: the Scene view's orbit camera is put at `eye` looking at `target` (the 3D view is switched on).
    bool SetEditorView(const float eye[3], const float target[3]) override;
    /// The running editor: View > Automation Link's "Allow scripts from Automation" (ScriptsFlag). A headless host an
    /// agent started itself: allowed.
    bool ScriptsAllowed() const override;
    /// A notice line in the Console (the editor's log): "Automation ran a script (N lines, lua)".
    void NoteScriptRun(const std::string& language, int lines) override;
    /// Steps in the editor's undo history (the AI agent's "Undo this run" counts with it).
    int UndoCount() const override;
    /// viewport.screenshot through ViewCaptureHook() (the editor program's OkayRenderer); false when none is set.
    bool CaptureView(const okay::testing::SceneRenderOptions& options, okay::Image& out, std::string& renderer, std::string& why) override;
    /// An asset file a command wrote rides on the command's undo step (EditorState::AttachUndoFiles).
    void RecordFileEdit(const std::string& path, bool hadBefore, const std::string& before, const std::string& after) override;

private:
    okay::editor::EditorState& m_ed;
    std::string m_kind;
    std::uint64_t m_revision = 0;
    int m_depth = 0;
    bool m_group = false;
};

/// How the editor program draws a picture for viewport.screenshot with its own renderer (OkayRenderer, editor/main.cpp sets
/// it): the scene, the view and size in `options`, the picture into `out` (RGBA, opaque, rows top-down), `renderer` named.
/// False with `why` when it cannot. Null (the default: okay mcp --headless, the tests unless they set one): the software
/// renderer draws.
using ViewCaptureFn = bool (*)(okay::Scene& scene, const okay::testing::SceneRenderOptions& options, okay::Image& out, std::string& renderer, std::string& why);
inline ViewCaptureFn& ViewCaptureHook() { static ViewCaptureFn fn = nullptr; return fn; }

/// Hand the editor's commands to the automation table (once; later calls do nothing). The hosts call it before they
/// first use okay::automation::Commands().
void RegisterEditorCommands();

/// The visual script graph commands (AutomationVs.cpp), added by RegisterEditorCommands.
void AddVsCommands(okay::automation::Registry& r);

/// The modeling commands (AutomationModeling.cpp): every model.* command, added by RegisterEditorCommands.
void AddModelingCommands(okay::automation::Registry& r);
/// model.build and model.measure (AutomationModelBuild.cpp), added by AddModelingCommands.
void AddModelBuildCommands(okay::automation::Registry& r);
/// model.recipe.make (AutomationModelRecipe.cpp), also model.build's builder: make a model from `recipe` (null: the call's
/// "recipe"), with the call's values, seed, name, scale, color, colors, parent, position and rotation. `made` gets its root.
okay::automation::Result MakeRecipeModel(okay::automation::Call& c, okay::editor::EditorState& ed, const okay::json::Value* recipe, okay::GameObject** made);
/// How many of them the table refused (a taken or malformed name): 0 in a working build; a test checks it.
inline int& ModelingCommandsRefused() { static int n = 0; return n; }
/// The Mesh Renderer of the object a command's "object" parameter names (null with `e` set when there is no such
/// object or it has none), a mesh's counts as {vertices, triangles, openEdges, name}, and an array parameter as
/// whole numbers (a huge number is held at the end of the int range instead of an undefined cast; an entry that is
/// not a number is skipped). Shared by the command files that work on meshes.
okay::MeshRenderer* MeshOf(okay::automation::Call& c, okay::editor::EditorState& ed, okay::automation::Error& e, okay::GameObject** out = nullptr);
okay::json::Value MeshJson(const okay::Mesh& m);
std::vector<int> IntList(okay::automation::Call& c, const char* name);
/// The object that is in Shape editing (the editor's mesh edit mode) right now, or null. Shape editing lives in the
/// editor program, which sets this; a host without it (okay mcp, the tests) leaves it null. The modeling commands
/// refuse to change that object's mesh, because the picked parts and the Shape editing undo steps count on it.
inline okay::GameObject* (*&ShapeEditedObject())() { static okay::GameObject* (*fn)() = nullptr; return fn; }

/// The mesh-only half of each model.* command: the command's parameters in, its answer out, no scene and no editor.
/// The commands are thin wrappers over these (find the object, call, refit the collider), and a test can run them
/// on a bare Mesh. Each calls the engine (ModelOps.hpp, MeshDescribe.hpp, Mesh's shapes, Guided.hpp) and adds nothing
/// of its own to the modeling.
namespace modelcmd {
/// model.ops: the engine's table as a short list, or one row in full when `params.op` names it.
okay::automation::Result Ops(const okay::json::Value& params);
/// model.apply on `mesh`: one operation or a list of steps, all or nothing. `otherModel` answers a step's "other"
/// (the second model of "boolean"): the mesh to use, or null with nothing found.
using OtherModel = std::function<const okay::Mesh*(const std::string& name, std::string& why)>;
okay::automation::Result Apply(okay::Mesh& mesh, const okay::json::Value& params, const OtherModel& otherModel = {});
/// model.faces, model.pick, model.check and model.info on `mesh` (sizes times `scale`, the object's scale).
okay::automation::Result Faces(const okay::Mesh& mesh, const okay::json::Value& params, const okay::Vec3& scale = okay::Vec3{1, 1, 1});
okay::automation::Result Pick(const okay::Mesh& mesh, const okay::json::Value& params);
okay::automation::Result Check(const okay::Mesh& mesh, const okay::json::Value& params);
okay::json::Value Info(const okay::Mesh& mesh, const okay::Vec3& scale = okay::Vec3{1, 1, 1});
/// A curve object's definition by its name (model.shape's loft, sweep and patch may name curve objects): false with `why`
/// when there is no such object or it is not a curve.
using CurveLookup = std::function<bool(const std::string& name, okay::json::Value& spec, std::string& why)>;
/// model.shape: the mesh its parameters describe (`out` is set only on success). `curves` answers curve object names
/// (none: only points and curve definitions are taken).
okay::automation::Result Shape(const okay::json::Value& params, okay::Mesh& out, const CurveLookup& curves = {});
/// The surfaces from curves (AutomationModelCurves.cpp): loft, sweep, revolve, patch, skin. IsCurveShape says whether
/// model.shape's `kind` is one; CurveShape makes it. CurvePoints samples a curve definition ({kind, points ...}, as
/// model.curve.make takes) into points.
bool IsCurveShape(const std::string& kind);
okay::automation::Result CurveShape(const std::string& kind, const okay::json::Value& params, const CurveLookup& curves, okay::Mesh& out);
bool CurvePoints(const okay::json::Value& spec, std::vector<okay::Vec3>& pts, bool& closed, std::string& why);
/// model.template.list; the design model.template.make's parameters describe (`out` set only on success); a
/// design with changes laid over it (model.template.set's "setting"/"value" or "values", "designs"); its mesh;
/// and model.template.check's report for a design.
okay::automation::Result TemplateList(const okay::json::Value& params);
okay::automation::Result TemplateDesign(const okay::json::Value& params, okay::modeling::guided::Recipe& out);
okay::automation::Result TemplateChange(const okay::modeling::guided::Recipe& stored, const okay::json::Value& params, okay::modeling::guided::Recipe& out);
okay::automation::Result TemplateMesh(const okay::modeling::guided::Recipe& design, okay::Mesh& out);
okay::automation::Result TemplateCheck(const okay::modeling::guided::Recipe& design);
/// The objects with a model at or under `g` (active ones, `g` first, then its children in order): a model.build model's parts.
void MeshParts(okay::GameObject* g, std::vector<okay::GameObject*>& out);
/// model.repair on `mesh` (fixes in place; the answer lists what was done and what is left).
okay::automation::Result Repair(okay::Mesh& mesh, const okay::json::Value& params);
/// model.views on `mesh` (sizes times `scale`): each side's outline as text; the drawn views go to `views` when given.
okay::automation::Result Views(const okay::Mesh& mesh, const okay::json::Value& params, const okay::Vec3& scale = okay::Vec3{1, 1, 1},
                               std::vector<okay::modeling::ModelView>* views = nullptr);
/// model.compare on `mesh`: sizes, proportions, budget, symmetry and reference outlines. `loadImage` reads a picture
/// file a reference names (false with a reason when it cannot).
okay::automation::Result Compare(const okay::Mesh& mesh, const okay::json::Value& params, const okay::Vec3& scale,
                                 const std::function<bool(const std::string&, okay::Image&, std::string&)>& loadImage);
/// model.bake's maps for `low` from `high` (null = from `low` itself); the pictures go to `out`.
okay::automation::Result Bake(const okay::Mesh& low, const okay::Mesh* high, const okay::json::Value& params, okay::modeling::BakeResult& out);
/// model.guide's text.
const char* Guide();
/// A common prop's word ("chair", "car", "table lamp", "chairs"): the guided template and start design that make it, or
/// the parts recipe model.build makes it from (AutomationModelBuild.cpp). False when the word names nothing.
bool FindPropWord(const std::string& word, std::string& templateId, std::string& start, std::string& partsRecipe);
/// Every word, as [{word, makes}] for model.template.list.
okay::json::Value PropWords();
/// The longest answer a read-back command gives, in characters: under the AI agent's cut-off (AgentSettings::resultChars, 8000).
constexpr std::size_t kAnswerChars = 7000;
} // namespace modelcmd

/// The editor state behind a command's host (null for a host that is not an EditorHost).
okay::editor::EditorState* EditorOf(okay::automation::Call& c);
using EditorHandler = std::function<okay::automation::Result(okay::automation::Call&, okay::editor::EditorState&)>;
/// A command that needs the editor: the NeedsEditor flag added, the handler handed the EditorState.
okay::automation::Command EditorCommand(const char* name, const char* summary, std::vector<okay::automation::Param> params,
                                        const char* result, unsigned flags, EditorHandler handler,
                                        std::vector<std::string> errors = {}, const char* undoName = "");
/// A file a command names: as given when it exists, else inside the project, else inside its Assets folder; for a name
/// found nowhere, `fallbackInAssets` gives the path it would have inside Assets (a file to create), else it is returned as given.
std::string ProjectFile(const okay::editor::EditorState& ed, const std::string& given, bool fallbackInAssets = false);

// ---- The running editor's automation link (View > Automation Link) -----------------------------------------------------

/// The menu toggle's flag. Read from (and written back to) the editor's per-user file automation_link.txt the first time
/// it is used, so the choice is remembered; off by default.
bool& LinkFlag();
/// View > Automation Link's "Allow scripts from Automation" (script.run). On by default (owner, 2026-11-28); remembered
/// with the link's own choice in automation_link.txt.
bool& ScriptsFlag();
/// Once a frame on the main thread: start or stop the link to follow LinkFlag(), then answer what clients sent (each
/// line is run through an McpServer on `ed`). Never waits.
void LinkFrame(okay::editor::EditorState& ed);
/// The link itself, without the menu flag: `on` starts it (once) and answers clients, off stops it. False when it is not
/// running (off, or it could not start: the log says why). `kind` is what automation.host reports ("editor").
/// LinkFrame calls it; `okay automation link` runs it on a windowless editor state.
bool LinkPoll(okay::editor::EditorState& ed, bool on, const std::string& kind = "editor");
/// "Automation link on (port 51234, 1 client)" / "" when off: for the status bar or the menu tip.
std::string LinkStatus();
/// For the Connect to Claude panel: agents connected now, the last command one ran ("" = none yet), the project the
/// link serves.
int LinkClients();
std::string LinkLastCommand();
std::string LinkProject();
/// The Connect to Claude panel (AutomationPanel.cpp): open or not (View > Automation Link toggles it; it opens by itself
/// when the link is turned on), and drawing it. `exeDir` is the editor's folder (where okay.exe is looked for).
bool& PanelFlag();
void DrawConnectPanel(okay::editor::EditorState& ed, const std::string& exeDir);
/// Stop the link now (the editor is closing).
void LinkShutdown();
/// Every command the editor offers is in the table (the editor's own, and the okay command line's where this program has
/// it). The link and the AI agent call it before they first use okay::automation::Commands().
void EnsureEditorCommands();
/// The person's Claude Code on this computer (AutomationClaudeCode.cpp), for the AI agent's "Claude Code (your Claude plan)"
/// backend.
struct ClaudeCodeStatus {
    bool found = false;
    bool signedIn = false;
    std::vector<std::string> program;   ///< what starts it (the claude program; node and its script for an npm install)
    std::string method;                 ///< how it is signed in (claude auth status: "claude.ai", ...)
    std::string message;                ///< plain words for the panel: what is wrong and what to do
};
/// Where Claude Code is: OKAY_CLAUDE_CODE (words split by '|', for tests), PATH, then where its installers put it. Empty:
/// not found.
std::vector<std::string> FindClaudeCode();
/// Find it and ask whether it is signed in (`claude auth status` exits 0 when it is). Runs a short program: call it when
/// the panel opens or the person asks, not every frame.
ClaudeCodeStatus CheckClaudeCode();
/// Runs `claude -p` for the agent through okay's process starter, without the person's API key in its environment.
std::unique_ptr<okay::automation::AgentProcess> MakeClaudeCodeProcess();
/// How a program finds and starts Claude Code. The editor model (okay_editor_core) starts no programs, so these are empty
/// there; AutomationClaudeCode.cpp fills them in when a program links it (the editor, the okay program), and then every
/// EditorAgent made afterwards uses them. A host without it (the mobile app) has the API-key backend only.
struct ClaudeCodeBackend {
    std::function<ClaudeCodeStatus()> check;
    std::function<std::unique_ptr<okay::automation::AgentProcess>()> make;
};
inline ClaudeCodeBackend& DefaultClaudeCodeBackend() { static ClaudeCodeBackend b; return b; }
/// More automation commands a program adds after the editor's own (the editor: the okay command line's, when it has the
/// Command Line panel). EnsureEditorCommands hands it to okay::automation::AddProvider as "cli". Null: none.
inline void (*&MoreEditorCommands())(okay::automation::Registry&) { static void (*fn)(okay::automation::Registry&) = nullptr; return fn; }

/// The editor's AI agent (the AI Agent tab of the Connect to Claude window, AutomationPanel.cpp, draws it): one run at a
/// time on the editor's own state, so its steps land in the editor's Undo history. ImGui-free.
struct EditorAgent {
    std::unique_ptr<EditorHost> host;
    std::unique_ptr<okay::automation::Agent> agent;
    okay::automation::AgentSettings settings;   ///< what the panel's controls set (model, limits, ask first, scripts)
    okay::editor::EditorState* ed = nullptr;
    /// How the agent reaches the API and finds the key (tests replace them).
    std::function<std::unique_ptr<okay::automation::AgentTransport>()> makeTransport = &okay::automation::MakeHttpAgentTransport;
    std::function<std::string(std::string*)> findKey = [](std::string* src) { return okay::automation::AgentApiKey(src); };
    /// The Claude Code backend: how it is found and started (tests replace them), what was found, the steps held for
    /// approval (the link's sessions ask it), and the okay program Claude Code starts to reach this editor.
    std::function<ClaudeCodeStatus()> checkClaudeCode = DefaultClaudeCodeBackend().check;
    std::function<std::unique_ptr<okay::automation::AgentProcess>()> makeProcess = DefaultClaudeCodeBackend().make;
    ClaudeCodeStatus claude;
    bool claudeChecked = false;
    okay::automation::ApprovalGate gate;
    std::vector<std::string> okayProgram;
    /// Look for Claude Code (once, or again with `force`); the first time, a signed-in Claude Code becomes the backend
    /// (the owner's choice: the person's Claude plan first, an API key the other way).
    void CheckBackends(bool force = false);
    /// The same check on a worker (it starts a program, which takes a second or two): the window calls this, so a frame
    /// never waits on `claude auth status`. PollBackends (once a frame) takes the answer; checkingBackends() while it runs.
    void CheckBackendsAsync();
    void PollBackends();
    bool checkingBackends() const { return m_check != nullptr; }
    /// Begin a run of `task` on `ed` in a new chat. False with `error` (no key or no signed-in Claude Code, a run going on,
    /// an empty task).
    bool Start(okay::editor::EditorState& ed, const std::string& task, std::string& error);
    bool Running() const { return agent && agent->Running(); }

    // ---- The chat (the Connect to Claude window's AI Agent tab) ----
    /// The chats (saved one file each in the per-user folder's ai_chats, when "Save history" is on) and the current one.
    okay::automation::chat::ChatStore chats;
    std::string runningChat;   ///< the chat the running (or last) reply belongs to
    std::string agentChat;     ///< the chat whose conversation `agent` holds (its next message continues it)
    /// Read the settings and the saved chats (once; the window calls it). The settings file is ai_chat_settings.txt.
    void LoadChats();
    /// Save the settings (model, limits, ask first, and the chat options); call after a change.
    void SaveSettings() const;
    /// Send `text` in the current chat (a new chat when there is none): Claude answers with the conversation so far.
    bool Send(okay::editor::EditorState& ed, const std::string& text, std::string& error);
    /// Send the last question of the current chat again (its answer is dropped).
    bool Retry(okay::editor::EditorState& ed, std::string& error);
    /// Take back the question at `userIndex` of the current chat and everything after it; its text comes back for the
    /// input box (Edit and resend). The next Send goes on from the point before it.
    bool EditMessage(std::size_t userIndex, std::string& text);
    /// Start an empty chat and make it current.
    void NewChat();
    /// Copy the running reply into its chat (text as it streams, steps, tokens); at the end, save the chat. AgentFrame
    /// calls it once a frame; it does work only when the agent's revision or state changed.
    void SyncReply();
    std::uint64_t syncedRevision = 0;
    int syncedState = -1;
    /// Where the chats and the settings go ("" = nowhere: the tests, or no per-user folder).
    std::string chatFolder() const;
    std::string settingsFile() const;
    bool chatsLoaded = false;
    bool backendChosen = false;   ///< the settings file named a backend (then a signed-in Claude Code does not take over)

private:
    bool Launch(okay::editor::EditorState& ed, okay::automation::chat::Conversation& c, const std::string& text, bool rebuild,
                std::size_t userIndex, std::string& error);
    struct BackendCheck;
    std::shared_ptr<BackendCheck> m_check;
    std::string m_pendingResume;   ///< Edit / Retry on Claude Code: the session to fork from on the next Send
    bool m_rebuild = false;        ///< the next Send starts from the chat's messages (after an Edit)
    bool m_forkNext = false;       ///< Claude Code: the next Send forks m_pendingResume instead of resuming the chat's session
};
EditorAgent& TheEditorAgent();
/// Whether the AI Agent tab shows its Settings page instead of the chat (AutomationPanel.cpp; a menu or a test opens it).
bool& ChatSettingsOpen();
/// Advance the editor's agent (once a frame; LinkFrame calls it), so a run goes on while the window is closed. Never waits.
void AgentFrame(okay::editor::EditorState& ed);

} // namespace oked::automation
