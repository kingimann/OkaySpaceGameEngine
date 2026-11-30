#include "okay/Components/ScriptComponent.hpp"
#include "okay/Debug/ConsoleModel.hpp"
#include "okay/Testing/ObjectPath.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Scripting/ScriptDebug.hpp"
#include "okay/Scripting/ScriptHotReload.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include <algorithm>
#include <filesystem>
#include <system_error>
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Physics2D.hpp"
#include "okay/Physics/Physics3D.hpp"

#include <fstream>
#include <sstream>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace okay {

namespace {
// So a runtime error logged while this script runs names the object it belongs to.
ConsoleSource ScriptLogSource(GameObject* go, const std::string& path) {
    ConsoleSource s;
    if (!go) return s;
    s.guid = go->Guid();
    s.component = "ScriptComponent";
    s.path = path.empty() ? testing::ObjectPath(go) : path;
    s.kind = path.empty() ? ConsoleSource::Kind::Object : ConsoleSource::Kind::Script;
    return s;
}
}

// Parse an inspector value string into a VsValue: true/false -> bool, a number
// -> float, new Vector3(x,y,z) -> Vec3, otherwise a string (quotes stripped).
static vs::VsValue ParseFieldValue(const std::string& raw) {
    std::string s = raw;
    auto a = s.find_first_not_of(" \t");
    auto b = s.find_last_not_of(" \t");
    if (a == std::string::npos) return vs::VsValue{std::string{}};
    s = s.substr(a, b - a + 1);
    if (s == "true")  return vs::VsValue{true};
    if (s == "false") return vs::VsValue{false};
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front())
        return vs::VsValue{s.substr(1, s.size() - 2)};
    // Vector3 / Vector2 literal: pull the numbers out of the parentheses.
    if (s.find("Vector3") != std::string::npos || s.find("Vector2") != std::string::npos ||
        s.find("Vec3") != std::string::npos) {
        auto lp = s.find('('), rp = s.rfind(')');
        if (lp != std::string::npos && rp != std::string::npos && rp > lp) {
            std::string inside = s.substr(lp + 1, rp - lp - 1);
            for (char& c : inside) if (c == ',') c = ' ';
            std::istringstream is(inside);
            Vec3 v{0, 0, 0}; is >> v.x >> v.y >> v.z;
            return vs::VsValue{v};
        }
    }
    // Numeric? (allow a leading sign, digits, one dot, and an f/d suffix)
    char* end = nullptr;
    double d = std::strtod(s.c_str(), &end);
    if (end && end != s.c_str()) {
        while (*end == 'f' || *end == 'F' || *end == 'd' || *end == 'D') ++end;
        if (*end == '\0') return vs::VsValue{(float)d};
    }
    return vs::VsValue{s};
}

void ScriptComponent::ApplyFieldOverrides() {
    if (!m_vm) return;
    for (const auto& kv : fields)
        m_vm->SetGlobal(kv.first, ParseFieldValue(kv.second));
}

bool ScriptComponent::LoadSource(const std::string& source, std::string* error) {
    m_source = source;
    m_vm = CreateScriptVM(m_language);
    if (!m_vm) {
        std::string e = RemovedScriptLanguageMessage(m_language);
        if (e.empty()) e = "scripting backend '" + m_language + "' is not available in this build";
        if (error) *error = e;
        OKAY_ERROR(e);
        return false;
    }
    bool ok = m_vm->Load(source, error);
    if (ok) ApplyFieldOverrides();   // override the script's defaults with inspector values
    return ok;
}

bool ScriptComponent::LoadFile(const std::string& path, std::string* error) {
    std::ifstream f(path);
    if (!f) { if (error) *error = "cannot open " + path; return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    m_path = path;
    {
        std::error_code ec;
        const auto t = std::filesystem::last_write_time(std::filesystem::u8path(path), ec);
        m_fileStamp = ec ? -1 : (long long)t.time_since_epoch().count();
    }
    return LoadSource(ss.str(), error);
}

std::string ScriptComponent::DebugFile() const {
    if (!m_path.empty()) return m_path;
    if (!gameObject) return "scene:?";
    int n = 0;
    for (ScriptComponent* sc : gameObject->GetComponents<ScriptComponent>()) {
        if (sc == this) break;
        ++n;
    }
    return "scene:" + gameObject->Guid() + "/" + std::to_string(n);
}

bool ScriptComponent::HotSwap(const std::string& source, HotReloadResult* out) {
    HotReloadResult r;
    auto finish = [&](bool ok) {
        r.ok = ok;
        hotreload::ReloadEvent ev{DebugFile(), gameObject ? gameObject->name : std::string(), m_language, r};
        hotreload::Note(ev);
        if (out) *out = std::move(r);
        return ok;
    };
    if (scriptdbg::ScriptDebugger::Get().Stopped()) {   // never pull the running version out from under a stopped script
        m_pendingSwap = source;
        m_hasPendingSwap = true;
        r.error = "the script is stopped in the debugger; the new version goes in when it carries on";
        if (out) *out = r;
        return false;
    }
    std::unique_ptr<IScriptVM> fresh = CreateScriptVM(m_language);
    if (!fresh) { r.error = "scripting backend '" + m_language + "' is not available in this build"; return finish(false); }
    // Check first, with no side effects: a file saved half-typed must not run any of its code.
    std::string err;
    m_host.gameObject = gameObject;   // the new version's top-level code sees this object, started or not
    m_host.transform = transform;
    m_host.component = this;
    fresh->Bind(&m_host);   // a backend that checks by loading runs its top level against this object
    if (!fresh->Validate(source, &err)) {
        r.error = err.empty() ? "the new version does not compile" : err;
        OKAY_ERROR("Hot reload of " + DebugFile() + " kept the running version: " + r.error);
        return finish(false);
    }
    fresh = CreateScriptVM(m_language);   // Validate may have left a half-loaded program behind (backends that Load to check)
    // The new version sees the same object while its top-level code runs.
    fresh->Bind(&m_host);
    {
        scriptdbg::ScriptFileScope scope(m_debugFile = DebugFile());
        if (!fresh->Load(source, &err)) {
            r.error = err.empty() ? "the new version failed to load" : err;
            OKAY_ERROR("Hot reload of " + DebugFile() + " kept the running version: " + r.error);
            return finish(false);
        }
    }
    if (m_vm) hotreload::CarrierFor(m_language)(*m_vm, *fresh, r);
    m_vm = std::move(fresh);
    m_source = source;
    if (m_started) m_vm->Bind(&m_host);
    OKAY_INFO("Hot reload: " + DebugFile() + " swapped in (" + std::to_string(r.kept.size()) + " values kept)");
    return finish(true);
}

void ScriptComponent::PollHotReload(float dt) {
    if (m_hasPendingSwap && !scriptdbg::ScriptDebugger::Get().Stopped()) {
        m_hasPendingSwap = false;
        HotSwap(std::move(m_pendingSwap));
        m_pendingSwap.clear();
    }
    if (m_path.empty() || !hotreload::Watching()) return;
    m_watchTimer += dt > 0.0f ? dt : 0.0f;
    if (m_watchTimer < hotreload::Interval()) return;
    m_watchTimer = 0.0f;
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(std::filesystem::u8path(m_path), ec);
    if (ec) return;
    const long long stamp = (long long)t.time_since_epoch().count();
    if (m_fileStamp < 0) { m_fileStamp = stamp; return; }
    if (stamp == m_fileStamp) return;
    m_fileStamp = stamp;   // a broken save is tried once, not every half second
    std::ifstream f(std::filesystem::u8path(m_path), std::ios::binary);
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    if (ss.str() == m_source) return;
    HotSwap(ss.str());
}

void ScriptComponent::Fire(const char* event) {
    if (!m_vm || !ScriptsRun(gameObject)) return;
    scriptdbg::ScriptFileScope scope(m_debugFile = DebugFile());
    m_vm->CallEvent(event);
}

void ScriptComponent::Start() {
    if (!m_vm) return;
    if (!ScriptsRun(gameObject)) { m_startDeferred = true; return; }
    m_startDeferred = false;
    m_host.gameObject = gameObject;
    m_host.transform  = transform;
    m_host.component  = this;
    m_vm->Bind(&m_host);
    ConsoleSourceScope scope(ScriptLogSource(gameObject, Path()));
    scriptdbg::ScriptFileScope fileScope(m_debugFile = DebugFile());
    m_vm->CallStart();
    m_started = true;
}

void ScriptComponent::Update(float dt) {
    if (!m_vm || !ScriptsRun(gameObject)) return;
    if (m_startDeferred) Start();
    PollHotReload(dt);
    if (!m_vm) return;
    ConsoleSourceScope scope(ScriptLogSource(gameObject, Path()));
    scriptdbg::ScriptFileScope fileScope(m_debugFile = DebugFile());
    m_host.transform = transform;
    // FixedUpdate(): whole fixed steps for the time that passed (at most 5 per frame
    // so a long hitch can't snowball), before this frame's Update.
    m_fixedAcc = std::min(m_fixedAcc + dt, kFixedStep * 5.0f);
    if (m_fixedAcc >= kFixedStep) {
        m_host.deltaTime = kFixedStep;
        okayapi::SetScriptDelta(kFixedStep);   // Okay.Time.delta inside on_step
        while (m_fixedAcc >= kFixedStep) { m_fixedAcc -= kFixedStep; m_vm->CallEvent("on_fixed_update"); }
    }
    m_host.deltaTime = dt;
    okayapi::SetScriptDelta(dt);
    m_vm->CallUpdate(dt);
    okayapi::SetScriptDelta(-1.0f);
}

void ScriptComponent::LateUpdate(float dt) {
    if (m_vm && !m_startDeferred && ScriptsRun(gameObject)) {
        ConsoleSourceScope scope(ScriptLogSource(gameObject, Path()));
        scriptdbg::ScriptFileScope fileScope(m_debugFile);
        okayapi::SetScriptDelta(dt);
        m_vm->CallEvent("on_late_update");
        okayapi::SetScriptDelta(-1.0f);
    }
}

void ScriptComponent::OnDestroy() {
    if (!m_vm || m_startDeferred || !ScriptsRun(gameObject)) return;   // never started: nothing to tear down
    // OnDisable once: not again if the object was already switched off.
    if (gameObject && gameObject->active) m_vm->CallEvent("on_disable");
    m_vm->CallEvent("on_destroy");
}

void ScriptComponent::OnEnable() {
    if (m_vm && m_started && ScriptsRun(gameObject)) m_vm->CallEvent("on_enable");
}

void ScriptComponent::OnPoolReuse() {
    if (!m_vm || !m_started) return;
    const std::string source = m_source;   // LoadSource replaces m_source with its argument
    std::string error;
    if (!LoadSource(source, &error)) return;   // it compiled before, so this does not fail
    m_started = false;
    m_startDeferred = true;   // start() runs before the next update()
    m_fixedAcc = 0.0f;
}

void ScriptComponent::OnDisable() {
    if (m_vm && m_started && ScriptsRun(gameObject)) m_vm->CallEvent("on_disable");
}

void ScriptComponent::FireWithObject(const char* event, GameObject* other) {
    if (!m_vm || !ScriptsRun(gameObject)) return;
    // OkayScript gets a reference that carries the object's instance id (it still
    // prints and compares as the name), so a bullet that hits the third "Enemy"
    // acts on that copy, not the first one with the name (#888 Finding 108).
    // Lua gets the same (as a GameObject). Other languages keep receiving the name.
    const bool okay = std::strcmp(m_vm->Language(), "okayscript") == 0
                      || std::strcmp(m_vm->Language(), "lua") == 0          // Lua handlers get the GameObject too
                      || std::strcmp(m_vm->Language(), "javascript") == 0   // and JavaScript ones
                      || std::strcmp(m_vm->Language(), "csharp") == 0;      // and C# ones (OnTriggerEnter(Collider other))
    vs::VsValue name = (okay && other) ? vs::VsValue::Object(other->InstanceId())
                                       : vs::VsValue(other ? other->name : std::string());
    m_vm->SetGlobal("other", name);
    scriptdbg::ScriptFileScope fileScope(m_debugFile = DebugFile());
    m_vm->CallEventWith(event, name);
}
// Contact details for the handler about to run: contact_point / contact_normal
// (vectors), the same as contact_x/_y/_z and contact_nx/_ny/_nz numbers,
// impact_speed (how hard it hit; 0 for triggers) and other_tag.
void ScriptComponent::SetContact(const Vec3& point, const Vec3& normal, float impactSpeed,
                                 GameObject* other) {
    if (!m_vm) return;
    okayapi::SetContact(point, normal, impactSpeed);   // Okay.Physics.contact_point & co. (every language)
    m_vm->SetGlobal("contact_point", vs::VsValue(point));
    m_vm->SetGlobal("contact_normal", vs::VsValue(normal));
    m_vm->SetGlobal("contact_x", vs::VsValue(point.x));
    m_vm->SetGlobal("contact_y", vs::VsValue(point.y));
    m_vm->SetGlobal("contact_z", vs::VsValue(point.z));
    m_vm->SetGlobal("contact_nx", vs::VsValue(normal.x));
    m_vm->SetGlobal("contact_ny", vs::VsValue(normal.y));
    m_vm->SetGlobal("contact_nz", vs::VsValue(normal.z));
    m_vm->SetGlobal("impact_speed", vs::VsValue(impactSpeed));
    m_vm->SetGlobal("other_tag", vs::VsValue(other ? other->tag : std::string()));
}
void ScriptComponent::FireOther(const char* event, Collider2D* c) {
    const TriggerContact2D* tc = Physics2D::CurrentTrigger();
    SetContact(tc ? Vec3{tc->point} : Vec3::Zero, tc ? Vec3{tc->normal} : Vec3::Zero, 0.0f,
               c ? c->gameObject : nullptr);
    FireWithObject(event, c ? c->gameObject : nullptr);
}
void ScriptComponent::FireOther(const char* event, Collider3D* c) {
    const TriggerContact3D* tc = Physics3D::CurrentTrigger();
    SetContact(tc ? tc->point : Vec3::Zero, tc ? tc->normal : Vec3::Zero, 0.0f,
               c ? c->gameObject : nullptr);
    FireWithObject(event, c ? c->gameObject : nullptr);
}
void ScriptComponent::FireOther(const char* event, const Collision2D& c) {
    SetContact(Vec3{c.point}, Vec3{c.normal}, c.impactSpeed, c.gameObject);
    FireWithObject(event, c.gameObject);
}
void ScriptComponent::FireOther(const char* event, const Collision3D& c) {
    SetContact(c.point, c.normal, c.impactSpeed, c.gameObject);
    FireWithObject(event, c.gameObject);
}

} // namespace okay
