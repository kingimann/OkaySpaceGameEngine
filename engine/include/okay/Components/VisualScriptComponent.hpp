#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/VisualScript/NodeGraph.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Core/Log.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {

/// Attaches a visual-script graph to a GameObject. The graph's "OnStart" entry
/// runs once and its "OnUpdate" entry runs every frame, with the component's
/// Transform and frame delta available to the nodes.
class VisualScriptComponent : public Behaviour {
public:
    /// Use an already-built graph.
    void SetGraph(std::unique_ptr<vs::NodeGraph> graph) { AdoptGraph(std::move(graph)); }
    /// Build the graph from the OkayVS text format. Returns false on parse error.
    bool LoadFromText(const std::string& text, std::string* error = nullptr);
    /// Load a graph from a .okayvs file.
    bool LoadFromFile(const std::string& path, std::string* error = nullptr);

    vs::NodeGraph* Graph() const { return m_graph.get(); }
    /// The last OkayVS text loaded (retained for editing and serialization).
    const std::string& Source() const { return m_source; }
    /// The .okayvs file this graph came from ("" = embedded text only). Saving
    /// the graph in the editor reloads every object that uses the file.
    const std::string& Path() const { return m_path; }
    void SetPath(const std::string& p) { m_path = p; m_scenePath.clear(); if (m_graph) m_graph->debugKey = p; }
    /// The loader's form: `resolved` is the file opened (Path()), `written` the text the scene file had, e.g.
    /// "movement.okayvs" next to the scene. Saving writes `written` back while the component still uses that file, so a
    /// scene does not take this machine's full path on its first save (#888 F42).
    void SetPathFromScene(const std::string& written, const std::string& resolved) { SetPath(resolved); m_scenePath = written; }
    /// What a scene file stores for this graph: the text it was loaded with while Path() is still that file, else Path().
    const std::string& ScenePath() const { return m_scenePath.empty() ? m_path : m_scenePath; }
    /// Re-read the file (keeps variables). False if there's no file or it doesn't parse.
    bool Reload(std::string* error = nullptr);
    /// The last load error ("" = the graph loaded fine).
    const std::string& LastError() const { return m_error; }
    /// The graph's blackboard (live values in Play mode).
    const std::unordered_map<std::string, vs::VsValue>& Variables() const { return m_ctx.variables; }
    /// Read back a blackboard variable (handy for tests/gameplay glue).
    vs::VsValue GetVariable(const std::string& name) const;
    /// Run a named message: the entry of that name, and OnEvent:<name>.
    /// Send Message and Broadcast use this. Does nothing when the graph has neither.
    void Send(const std::string& message) {
        if (message.empty()) return;
        Fire(message.c_str(), nullptr);
        Fire(("OnEvent:" + message).c_str(), nullptr);
    }

    void Start() override;
    void Update(float dt) override;
    // Event entries: "OnCollision" / "OnOverlapBegin" (2D and 3D, on enter, plus the
    // "...Exit" pair) and the mouse events run with the other object available
    // to Other Name / Other Tag.
    // Collisions and triggers also leave the contact on the blackboard for the
    // Contact Point / Contact Normal / Impact Speed nodes.
    void OnCollisionEnter2D(const Collision2D& c) override { FireContact("OnCollision", c); }
    void OnCollisionEnter3D(const Collision3D& c) override { FireContact("OnCollision", c); }
    void OnTriggerEnter2D(Collider2D* other) override { FireTrigger("OnOverlapBegin", other); }
    void OnTriggerEnter3D(Collider3D* other) override { FireTrigger("OnOverlapBegin", other); }
    void OnTriggerStay2D(Collider2D* other) override { FireTrigger("OnOverlapContinue", other); }
    void OnTriggerStay3D(Collider3D* other) override { FireTrigger("OnOverlapContinue", other); }
    void OnCollisionExit2D(const Collision2D& c) override { FireContact("OnCollisionExit", c); }
    void OnCollisionExit3D(const Collision3D& c) override { FireContact("OnCollisionExit", c); }
    void OnTriggerExit2D(Collider2D* other) override { FireTrigger("OnOverlapEnd", other); }
    void OnTriggerExit3D(Collider3D* other) override { FireTrigger("OnOverlapEnd", other); }
    void OnMouseDown() override { Fire("OnClick", gameObject); Fire("OnMouseDown", gameObject); }
    void OnMouseUp() override   { Fire("OnMouseUp", gameObject); }
    void OnMouseOver() override { Fire("OnMouseOver", gameObject); }
    void OnCollisionStay2D(const Collision2D& c) override { FireContact("OnCollisionStay", c); }
    void OnCollisionStay3D(const Collision3D& c) override { FireContact("OnCollisionStay", c); }
    void LateUpdate(float dt) override;
    /// "OnDestroy": runs while the object still exists (it may spawn effects).
    void OnDestroy() override;
    /// "OnEnable" (when it starts, before On Start, and each time the object is
    /// switched back on) / "OnDisable" (switched off during play).
    void OnEnable() override  { if (m_started) Fire("OnEnable", nullptr); }
    void OnDisable() override { if (m_started) Fire("OnDisable", nullptr); }
    /// "OnFixedUpdate" runs at this fixed rate (steps per second), before On Update.
    static constexpr float kFixedStep = 1.0f / 50.0f;
    void OnMouseEnter() override { Fire("OnMouseEnter", gameObject); }
    void OnMouseExit() override { Fire("OnMouseExit", gameObject); }
    /// Clip events run "OnAnimEvent:<name>" (an On Anim Event node filtered to
    /// that name) and then the unfiltered "OnAnimEvent" entry.
    void OnAnimationEvent(const std::string& name) override {
        m_ctx.variables["anim_event"] = vs::VsValue(name);
        Fire(("OnAnimEvent:" + name).c_str(), nullptr);
        Fire("OnAnimEvent", nullptr);
    }
    /// A custom event from another graph (Send / Broadcast Event nodes) or from
    /// code: runs this graph's "On Custom Event" nodes named `name`. `value` is
    /// readable with the Event Value node; `sender` with Other Name.
    void SendEvent(const std::string& name, const vs::VsValue& value = {}, GameObject* sender = nullptr) {
        // A ping-pong of events between graphs would recurse forever: cap the depth.
        static int depth = 0;
        if (depth >= kMaxEventDepth) {
            if (m_graph) Log::Error("Visual Script on '", gameObject ? gameObject->name : std::string("?"),
                                    "': event '", name, "' was dropped - events triggered each other more than ",
                                    kMaxEventDepth, " times in a row (an endless event loop?)");
            return;
        }
        struct Depth { Depth() { ++depth; } ~Depth() { --depth; } } guard;
        m_ctx.variables["event_value"] = value;
        m_ctx.variables["event_name"] = vs::VsValue(name);
        std::string key = name;   // entry names are one token: "Player Hit" -> "Player_Hit"
        for (char& c : key) if (c == ' ' || c == '\t') c = '_';
        Fire(("OnEvent:" + key).c_str(), sender);
    }
    /// Run this graph's `entry` event nodes for an engine event (On Object Placed,
    /// On Logic Signal, ...): `other` is readable with Other Name, `name` / `value`
    /// with Event Name / Event Value. Nothing happens if the graph has no such node.
    void RaiseEvent(const char* entry, GameObject* other, const std::string& name = "",
                    const vs::VsValue& value = {}) {
        if (!m_graph || m_graph->Entries(entry).empty()) return;
        m_ctx.variables["event_name"] = vs::VsValue(name);
        m_ctx.variables["event_value"] = value;
        Fire(entry, other);
    }
    /// Set a blackboard variable from outside (Set Object Var node, gameplay code).
    /// Put each declared variable's default in its scope (object / scene / global) unless already set.
    void ApplyDeclDefaults();
    void SetVariable(const std::string& name, const vs::VsValue& v) { m_ctx.variables[name] = v; }

    /// Most custom events that may trigger each other in a chain within one call.
    static constexpr int kMaxEventDepth = 64;

private:
    bool m_started = false;         // Start() ran (OnStart fired)
    float m_fixedAcc = 0.0f;        // time banked toward the next OnFixedUpdate
    bool m_startDeferred = false;   // Start() arrived while scripts were off
    void SetContact(const Vec3& point, const Vec3& normal, float impactSpeed) {
        m_ctx.variables["contact_point"]  = vs::VsValue(point);
        m_ctx.variables["contact_normal"] = vs::VsValue(normal);
        m_ctx.variables["impact_speed"]   = vs::VsValue(impactSpeed);
    }
    void FireContact(const char* entryName, const Collision2D& c) {
        if (!m_graph) return;
        SetContact(Vec3{c.point}, Vec3{c.normal}, c.impactSpeed);
        Fire(entryName, c.gameObject);
        if (std::string(entryName) == "OnCollision") FireTagged("OnCollisionTag:", c.gameObject);
    }
    void FireContact(const char* entryName, const Collision3D& c) {
        if (!m_graph) return;
        SetContact(c.point, c.normal, c.impactSpeed);
        Fire(entryName, c.gameObject);
        if (std::string(entryName) == "OnCollision") FireTagged("OnCollisionTag:", c.gameObject);
    }
    void FireTrigger(const char* entryName, Collider2D* other) {
        if (!m_graph) return;
        const TriggerContact2D* tc = Physics2D::CurrentTrigger();
        SetContact(tc ? Vec3{tc->point} : Vec3::Zero, tc ? Vec3{tc->normal} : Vec3::Zero, 0.0f);
        GameObject* o = other ? other->gameObject : nullptr;
        Fire(entryName, o);
        if (std::string(entryName) == "OnOverlapBegin") FireTagged("OnTagEnter:", o);
        else if (std::string(entryName) == "OnOverlapContinue") FireTagged("OnTagStay:", o);
        else if (std::string(entryName) == "OnOverlapEnd") FireTagged("OnTagExit:", o);
    }
    void FireTrigger(const char* entryName, Collider3D* other) {
        if (!m_graph) return;
        const TriggerContact3D* tc = Physics3D::CurrentTrigger();
        SetContact(tc ? tc->point : Vec3::Zero, tc ? tc->normal : Vec3::Zero, 0.0f);
        GameObject* o = other ? other->gameObject : nullptr;
        Fire(entryName, o);
        if (std::string(entryName) == "OnOverlapBegin") FireTagged("OnTagEnter:", o);
        else if (std::string(entryName) == "OnOverlapContinue") FireTagged("OnTagStay:", o);
        else if (std::string(entryName) == "OnOverlapEnd") FireTagged("OnTagExit:", o);
    }
    void Fire(const char* entryName, GameObject* other) {
        if (!m_graph || !ScriptsRun(gameObject)) return;
        if (m_graph->Entries(entryName).empty()) return;
        m_ctx.gameObject = gameObject; m_ctx.transform = transform;
        GameObject* prev = m_ctx.other;
        m_ctx.other = other;
        m_graph->RunEntries(entryName, m_ctx);
        m_ctx.other = prev;
        CheckWatches();
    }
    // Polled events, rebuilt whenever a new graph is loaded.
    struct KeyEntry { std::string entry; char key; bool up; };
    struct TimerEntry { std::string entry; float period; float acc; };
    // On Variable Changed: the variables this graph watches, with the value each
    // had when last checked. Checked after every event and every frame.
    struct WatchEntry { std::string entry; int scope; std::string name; vs::VsValue last; bool had; };
    std::vector<WatchEntry> m_watches;
    bool m_checkingWatches = false;
    const vs::VsValue* WatchedValue(const WatchEntry& w);
    void CheckWatches();
    void ScanPolledEvents();
    const vs::NodeGraph* m_scanned = nullptr;
    std::vector<KeyEntry> m_keyEntries;
    std::vector<TimerEntry> m_timerEntries;
    struct ActionEntry { std::string entry; std::string action; int edge; };   // 0 pressed, 1 released, 2 held
    std::vector<ActionEntry> m_actionEntries;
    std::vector<std::string> m_gestureEntries;   // OnTap, OnSwipe:up, ...
    // On Button Clicked: the entry ("OnButtonClicked:Play") and the button object's name ("Play").
    struct ButtonEntry { std::string entry; std::string name; };
    std::vector<ButtonEntry> m_buttonEntries;
public:
    /// On Damaged: a hit this object took, kept until this graph's next frame runs the event.
    /// The damage listener (Damage.hpp) queues it; PollGameplay fires "OnDamaged" for each.
    struct PendingHit { float amount = 0.0f; std::string type; std::uint64_t source = 0; };
    void QueueDamaged(const PendingHit& h) { if (m_pendingHits.size() < 64) m_pendingHits.push_back(h); }
private:
    std::vector<PendingHit> m_pendingHits;
    float m_lastHealth = -1.0f;
    bool  m_sawHealth = false;
    bool  m_deathFired = false;
    void PollGameplay(float dt);
    void FireTagged(const char* prefix, GameObject* other);
    std::unique_ptr<vs::NodeGraph> m_graph;
    std::unique_ptr<vs::NodeGraph> m_pendingGraph;   // a reload that arrived while m_graph was running
    void ApplyPendingGraph();
    /// Swap in `graph`, copying node state (and parked chains) off the old one by file id.
    void AdoptGraph(std::unique_ptr<vs::NodeGraph> graph);
    vs::VsContext m_ctx;
    std::string m_source;
    std::string m_path;
    std::string m_scenePath;   // the scene file's text for m_path ("" = write m_path); see ScenePath
    long long m_fileStamp = -9223372036854775807LL - 1;   // hotreload::kNoFileTime; hot reload (okay/Scripting/ScriptHotReload.hpp): the graph file's time when last read
    float m_watchTimer = 0.0f;
    void PollHotReload(float dt);
    std::string m_error;
};

} // namespace okay
