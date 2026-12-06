#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/ComponentListLogic.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Components/SpriteAnimator.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <typeindex>
#include <unordered_set>
#include <unordered_map>

namespace okay {

namespace {
// Scenes can be built on loader threads (scene thumbnails, async loads), so the
// id registry is guarded.
std::mutex g_registryMutex;
component_list::InstanceTable<GameObject> g_registry;   // ids from 1, never reused (ComponentListLogic.hpp)

std::mutex g_rulesMutex;
std::atomic<bool> g_anyRules{false};
std::atomic<std::uint64_t> g_rulesGeneration{0};   // moves whenever a rule is added or the rules are cleared
std::unordered_map<std::type_index, std::vector<ComponentRules::Requirement>> g_requirements;
std::unordered_set<std::type_index> g_unique;
thread_local std::vector<std::type_index> t_applying;   // owners whose requirements are being added
std::string NewGuid() {   // caller holds g_registryMutex
    static std::mt19937_64 rng{std::random_device{}() ^ (std::uint64_t)std::chrono::steady_clock::now().time_since_epoch().count()};
    static const char* hex = "0123456789abcdef";
    std::string g(32, '0');
    for (int w = 0; w < 2; ++w) {
        std::uint64_t v = rng();
        for (int i = 0; i < 16; ++i) { g[(std::size_t)(w * 16 + i)] = hex[v & 15u]; v >>= 4; }
    }
    return g;
}
} // namespace

void ComponentRules::AddRequirement(std::type_index owner, Requirement req) {
    std::lock_guard<std::mutex> lock(g_rulesMutex);
    if (!component_list::AddRequirementTo(g_requirements[owner], req)) return;   // already declared
    g_anyRules = true;
    g_rulesGeneration.fetch_add(1, std::memory_order_relaxed);
}
void ComponentRules::SetUnique(std::type_index owner) {
    std::lock_guard<std::mutex> lock(g_rulesMutex);
    g_unique.insert(owner);
    g_anyRules = true;
    g_rulesGeneration.fetch_add(1, std::memory_order_relaxed);
}
bool ComponentRules::Any() { return g_anyRules.load(std::memory_order_relaxed); }
bool ComponentRules::IsUnique(std::type_index owner) {
    std::lock_guard<std::mutex> lock(g_rulesMutex);
    return g_unique.count(owner) != 0;
}
std::vector<ComponentRules::Requirement> ComponentRules::RequirementsOf(std::type_index owner) {
    std::lock_guard<std::mutex> lock(g_rulesMutex);
    auto it = g_requirements.find(owner);
    return it == g_requirements.end() ? std::vector<Requirement>{} : it->second;
}
void ComponentRules::Clear() {
    std::lock_guard<std::mutex> lock(g_rulesMutex);
    g_requirements.clear(); g_unique.clear(); g_anyRules = false;
    g_rulesGeneration.fetch_add(1, std::memory_order_relaxed);
}

namespace detail {
/// Moves whenever the RequireComponent / DisallowMultipleComponent rules change: the order a loader gives an
/// object's components depends on them (SceneSerializer keeps what it worked out per rule state).
std::uint64_t ComponentRulesGeneration() { return g_rulesGeneration.load(std::memory_order_relaxed); }
} // namespace detail

namespace {
thread_local int g_sceneFileLoad = 0;
}
SceneFileLoadScope::SceneFileLoadScope() { ++g_sceneFileLoad; }
SceneFileLoadScope::~SceneFileLoadScope() { --g_sceneFileLoad; }

void GameObject::ApplyRequirements(std::type_index owner) {
    if (g_sceneFileLoad > 0) return;   // the file already lists what the object has
    component_list::ApplyRequirements(
        t_applying, owner, [](std::type_index o) { return ComponentRules::RequirementsOf(o); },
        [this](const ComponentRules::Requirement& r) { return r.has(*this); },
        [this](const ComponentRules::Requirement& r) { r.add(*this); });
}

Component* GameObject::RequiredBy(const Component* component) const {
    if (!component || !ComponentRules::Any()) return nullptr;
    return component_list::RequiredBy<Component*>(
        m_components, const_cast<Component*>(component), [](const std::unique_ptr<Component>& c) { return c.get(); },
        [](const Component* c) { return std::type_index(typeid(*c)); },
        [](std::type_index t) { return ComponentRules::RequirementsOf(t); });
}

bool GameObject::SetGuid(const std::string& guid) {
    if (guid.empty() || guid.size() > 64) return false;
    for (char c : guid)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-')) return false;
    m_guid = guid;
    return true;
}

GameObject::GameObject(Scene* scene, std::string name)
    : name(std::move(name)), m_scene(scene) {
    std::lock_guard<std::mutex> lock(g_registryMutex);
    m_instanceId = g_registry.Add(this);
    m_guid = NewGuid();
}

GameObject::~GameObject() {
    std::lock_guard<std::mutex> lock(g_registryMutex);
    g_registry.Remove(m_instanceId);
}

GameObject* GameObject::FromInstanceId(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(g_registryMutex);
    GameObject* g = g_registry.Find(id);
    return (!g || g->m_destroyed) ? nullptr : g;
}

bool GameObject::HasLiveComponentInHierarchy() const {
    std::vector<const GameObject*> stack{this};   // explicit stack: a deep hierarchy cannot overflow
    while (!stack.empty()) {
        const GameObject* g = stack.back(); stack.pop_back();
        if (g->HasLiveComponent()) return true;
        if (g->transform)
            for (const Transform* c : g->transform->Children())
                if (c && c->gameObject) stack.push_back(c->gameObject);
    }
    return false;
}

bool GameObject::IsSelfOrDescendantOf(const GameObject* other) const {
    if (!other) return false;
    for (const Transform* t = transform; t; t = t->Parent())
        if (t->gameObject == other) return true;
    return false;
}

// The answer for this object, worked out for `epoch`. The walk climbs only until it meets an object whose
// answer is already known for this epoch (or an inactive one, or the top), then writes the answer into
// every object it passed on the way down. So after a change the first question costs the length of the
// chain, and every other object below that point finds its parent answered: the whole hierarchy is
// re-answered in linear time, however deep it is.
bool GameObject::ComputeActiveInHierarchy(std::uint64_t epoch) const {
    const GameObject* inlineBuf[32];
    std::vector<const GameObject*> big;
    std::size_t n = 0;
    auto push = [&](const GameObject* g) {
        if (big.empty() && n < 32) { inlineBuf[n++] = g; return; }
        if (big.empty()) big.assign(inlineBuf, inlineBuf + n);
        big.push_back(g);
        n = big.size();
    };
    auto at = [&](std::size_t i) { return big.empty() ? inlineBuf[i] : big[i]; };
    auto store = [epoch](const GameObject* g, bool answer) {
        g->m_activeCache.store((epoch << 1) | (answer ? 1u : 0u), std::memory_order_relaxed);
    };
    bool value = true;   // the answer for what is above the last object pushed (true past the top)
    std::uint64_t steps = 0;
    const GameObject* g = this;
    // The bound only keeps a corrupted pointer from spinning for ever; a hierarchy cannot loop (SetParent refuses it).
    for (long guard = 0; g && guard < (1L << 26); ++guard) {
        ++steps;
        const std::uint64_t seen = g->m_activeCache.load(std::memory_order_relaxed);
        if ((seen >> 1) == epoch) { value = (seen & 1u) != 0; break; }
        if (!g->active) { value = false; store(g, false); break; }
        push(g);
        const Transform* p = g->transform ? g->transform->Parent() : nullptr;
        g = p ? p->gameObject : nullptr;
    }
    for (std::size_t i = n; i-- > 0;) store(at(i), value);   // every object pushed is itself active, so it takes its parent's answer
    detail::g_activeWalkSteps.fetch_add(steps, std::memory_order_relaxed);
    return value;
}

void GameObject::NotifyComponentAdded(Component* component) {
    if (m_scene) m_scene->QueuePending(component);
}

void GameObject::MoveComponent(Component* component, int delta) {
    if (!component || component == transform || delta == 0) return;
    auto get = [](const std::unique_ptr<Component>& c) { return c.get(); };
    const int index = component_list::IndexOf(m_components, component, get);
    // Transform stays pinned at index 0; nothing else may occupy it.
    const int target = component_list::MoveTarget(index, delta, static_cast<int>(m_components.size()));
    if (target < 0) return;
    component_list::MoveItem(m_components, index, target);
    m_customOrder = true;   // arranged on purpose: the scene file keeps it
    if (m_scene) m_scene->MarkStructureChanged();   // lists of components kept by order (CachedComponents) are rebuilt
}

bool GameObject::ReorderComponents(const std::vector<Component*>& first) {
    // This object's own components named in `first` come right after the Transform, once each (ComponentListLogic.hpp).
    const int r = component_list::Reorder<Component*>(m_components, static_cast<Component*>(transform), first,
                                                      [](const std::unique_ptr<Component>& c) { return c.get(); });
    if (r < 0) return false;
    m_customOrder = true;
    if (r == 0) return false;
    if (m_scene) m_scene->MarkStructureChanged();   // lists of components kept by order (CachedComponents) are rebuilt
    return true;
}

bool GameObject::RemoveComponent(Component* component) {
    if (!component || component == transform) return false; // Transform is permanent
    // Only a component of this object (found by address: nothing is read through the pointer yet).
    auto find = [&]() {
        for (auto it = m_components.begin(); it != m_components.end(); ++it)
            if (it->get() == component) return it;
        return m_components.end();
    };
    if (find() == m_components.end()) return false;
    if (component->m_removing) return false;   // already on its way out: its own OnDisable / OnDestroy asked again
    component->m_removing = true;
    std::vector<Component*> parts;
    component->CollectOwnedParts(parts);
    for (Component* part : parts) RemoveComponent(part);
    component->DeliverDisableBeforeDestroy();
    component->OnDestroy();
    // Those callbacks may add or remove components of this object (the list can have moved or
    // shifted), so the position is looked up again, never kept from before.
    auto it = find();
    if (it == m_components.end()) return false;
    // Notify after OnDestroy: a query it runs can't cache a component about to be freed.
    if (m_scene) m_scene->NotifyComponentRemoved(component);
    m_components.erase(it);
    return true;
}

// The physics matrix reads each collider's own layer. A collider that is on its object's layer follows the object when
// the object moves to another layer; one set on purpose to a different layer keeps it (#888 finding 152).
static void MoveLayer(GameObject& g, int newLayer) {
    const int old = g.layer;
    g.layer = newLayer;
    if (old == newLayer) return;
    for (const auto& c : g.Components()) c->OnObjectLayerChanged(old, newLayer);   // the colliders follow (Component hook)
}

bool GameObject::SetLayer(int newLayer, bool includeChildren) {
    if (newLayer < 0 || newLayer > 31) return false;
    if (!includeChildren) { MoveLayer(*this, newLayer); return true; }
    std::vector<GameObject*> stack{this};   // explicit stack: a deep hierarchy cannot overflow
    while (!stack.empty()) {
        GameObject* g = stack.back(); stack.pop_back();
        MoveLayer(*g, newLayer);
        if (g->transform)
            for (Transform* c : g->transform->Children())
                if (c && c->gameObject) stack.push_back(c->gameObject);
    }
    return true;
}

std::string GameObject::Path() const {
    std::vector<const GameObject*> chain;
    for (const GameObject* g = this; g;) {
        chain.push_back(g);
        const Transform* p = g->transform ? g->transform->Parent() : nullptr;
        g = p ? p->gameObject : nullptr;
    }
    std::string out;
    for (std::size_t i = chain.size(); i-- > 0;) {
        out += chain[i]->name;
        if (i > 0) out += '/';
    }
    return out;
}

namespace {
// A sprite animator draws through the sprite on the same object. Declared once, for every build.
struct SpriteAnimatorNeedsRenderer {
    SpriteAnimatorNeedsRenderer() { RequireComponent<SpriteAnimator, SpriteRenderer>(); }
};
const SpriteAnimatorNeedsRenderer kSpriteAnimatorNeedsRenderer;
}

void GameObject::StripToTransform() {
    for (std::size_t i = m_components.size(); i-- > 0;)
        if (Component* c = m_components[i].get(); c != static_cast<Component*>(transform)) {
            // The scene records the freed address in its removal watches before the
            // free, so a StartComponent watching while an OnDestroy destroyed the
            // whole object skips the freed component instead of touching it (#735).
            if (m_scene) m_scene->NotifyComponentRemoved(c);
            m_components.erase(m_components.begin() + (long)i);
        }
    active = false;
    m_destroyed = true;
}

} // namespace okay
