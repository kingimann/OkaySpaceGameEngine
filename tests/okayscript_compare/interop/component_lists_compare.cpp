// The engine's object ids and component lists against their OkayScript port (okayscript/engine/scene/
// component_lists.okay through component_lists_c.okay). GameObject.cpp cannot be linked on its own (it needs the scene,
// the component classes and the renderer's), so its rules were moved unchanged into
// engine/include/okay/Scene/ComponentListLogic.hpp, which GameObject now calls; this program runs the same header on
// plain data: the id table (InstanceTable), RequireComponent's list and loop (AddRequirementTo, ApplyRequirements),
// RequiredBy, MoveComponent (IndexOf, MoveTarget, MoveItem), ReorderComponents (Reorder) and where a lookup starts
// (FirstToSearch). What GameObject does around those calls (a C++ type check per component, the unique test, the
// Transform coming back, the erase in RemoveComponent and StripToTransform) is written here as GameObject.hpp/.cpp
// write it, with a component type as a number and dynamic_cast as a walk up the base types.
// Random type trees (types derived from Component and from Transform), random rules (requirement chains, loops,
// a type that needs itself, needs of the Transform or of Component, unique types, rules cleared), and 300 objects each
// getting random steps: add, get one, get all, remove (also the Transform, a component of another object, none),
// move by a delta, reorder (with nulls, repeats, the Transform and strangers), RequiredBy, Destroy (strip to the
// Transform), free, and id lookups of live, destroyed, freed and never-issued ids. After every step the answers, the
// object's whole list and its custom-order flag must be the same; at the end every object, the live count and the rule
// generation. Our own code.
#include "c_abi.hpp"
#include "okay/Scene/ComponentListLogic.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_cl_new();
OKAY_C void okay_cl_free(uint64_t h);
OKAY_C int32_t okay_cl_add_type(uint64_t h, int32_t base);
OKAY_C bool okay_cl_is_a(uint64_t h, int32_t type, int32_t base);
OKAY_C bool okay_cl_add_requirement(uint64_t h, int32_t owner, int32_t type);
OKAY_C void okay_cl_set_unique(uint64_t h, int32_t owner);
OKAY_C void okay_cl_clear_rules(uint64_t h);
OKAY_C bool okay_cl_any(uint64_t h);
OKAY_C uint64_t okay_cl_generation(uint64_t h);
OKAY_C uint64_t okay_cl_create(uint64_t h);
OKAY_C bool okay_cl_alive(uint64_t h, uint64_t id);
OKAY_C void okay_cl_strip(uint64_t h, uint64_t id);
OKAY_C void okay_cl_forget(uint64_t h, uint64_t id);
OKAY_C uint64_t okay_cl_live_count(uint64_t h);
OKAY_C int32_t okay_cl_add_component(uint64_t h, uint64_t id, int32_t type);
OKAY_C int32_t okay_cl_get_component(uint64_t h, uint64_t id, int32_t type);
OKAY_C int32_t okay_cl_get_components(uint64_t h, uint64_t id, int32_t type, int32_t* out, uint64_t max);
OKAY_C bool okay_cl_remove_component(uint64_t h, uint64_t id, int32_t serial);
OKAY_C void okay_cl_move_component(uint64_t h, uint64_t id, int32_t serial, int32_t delta);
OKAY_C bool okay_cl_reorder(uint64_t h, uint64_t id, const int32_t* first, uint64_t n);
OKAY_C int32_t okay_cl_required_by(uint64_t h, uint64_t id, int32_t serial);
OKAY_C int32_t okay_cl_count(uint64_t h, uint64_t id);
OKAY_C int32_t okay_cl_at(uint64_t h, uint64_t id, int32_t k);
OKAY_C int32_t okay_cl_type_of(uint64_t h, int32_t serial);
OKAY_C bool okay_cl_custom_order(uint64_t h, uint64_t id);
}

namespace {

namespace cl = okay::component_list;

constexpr int kComponent = 0;
constexpr int kTransform = 1;

struct Req {
    int type;
};

struct Obj {
    uint64_t id = 0;
    std::vector<int> comps;   // serials; comps[0] is the Transform
    int transform = 0;
    bool destroyed = false;
    bool customOrder = false;
};

// GameObject's side, on numbers.
struct Model {
    std::vector<int> bases{-1, kComponent};
    std::unordered_map<int, std::vector<Req>> requirements;
    std::unordered_set<int> unique;
    bool anyRules = false;
    uint64_t generation = 0;
    cl::InstanceTable<Obj> table;
    std::deque<Obj> objects;   // stable addresses for the table
    std::vector<int> compType{-1};
    std::vector<int> applying;

    int AddType(int base) { bases.push_back(base); return int(bases.size()) - 1; }
    bool IsA(int t, int base) const {
        for (int k = t; k >= 0; k = bases[size_t(k)]) if (k == base) return true;
        return false;
    }
    // ComponentRules
    bool AddRequirement(int owner, int type) {
        if (!cl::AddRequirementTo(requirements[owner], Req{type})) return false;
        anyRules = true;
        ++generation;
        return true;
    }
    void SetUnique(int owner) { unique.insert(owner); anyRules = true; ++generation; }
    void Clear() { requirements.clear(); unique.clear(); anyRules = false; ++generation; }
    std::vector<Req> RequirementsOf(int owner) const {
        auto it = requirements.find(owner);
        return it == requirements.end() ? std::vector<Req>{} : it->second;
    }
    // GameObject's constructor (and Scene::CreateGameObject's AddComponent<Transform>), ~GameObject, FromInstanceId
    uint64_t Create() {
        objects.emplace_back();
        Obj& o = objects.back();
        o.id = table.Add(&o);
        o.transform = NewComponent(o, kTransform);
        return o.id;
    }
    void Forget(uint64_t id) { table.Remove(id); }
    Obj* Find(uint64_t id) const {
        Obj* g = table.Find(id);
        return (!g || g->destroyed) ? nullptr : g;
    }
    int NewComponent(Obj& o, int type) {
        compType.push_back(type);
        o.comps.push_back(int(compType.size()) - 1);
        return o.comps.back();
    }
    // GetComponent<T> / GetComponents<T>: FirstComponentToSearch, then exact type or dynamic_cast (here: IsA)
    size_t First(const Obj& o, int type) const {
        return cl::FirstToSearch(IsA(kTransform, type), !o.comps.empty() && o.comps[0] == o.transform);
    }
    int GetComponent(const Obj& o, int type) const {
        for (size_t i = First(o, type); i < o.comps.size(); ++i)
            if (IsA(compType[size_t(o.comps[i])], type)) return o.comps[i];
        return 0;
    }
    int GetComponents(const Obj& o, int type, int32_t* out, uint64_t max) const {
        int found = 0;
        for (size_t i = First(o, type); i < o.comps.size(); ++i)
            if (IsA(compType[size_t(o.comps[i])], type)) {
                if (uint64_t(found) < max) out[found] = o.comps[i];
                ++found;
            }
        return found;
    }
    // AddComponent<T>
    int AddComponent(Obj& o, int type) {
        if (type == kTransform && o.transform) return o.transform;
        if (anyRules) {
            if (unique.count(type))
                if (int existing = GetComponent(o, type)) return existing;
            cl::ApplyRequirements(
                applying, type, [this](int owner) { return RequirementsOf(owner); },
                [this, &o](const Req& r) { return GetComponent(o, r.type) != 0; },
                [this, &o](const Req& r) { AddComponent(o, r.type); });
        }
        return NewComponent(o, type);
    }
    // RemoveComponent (without the callbacks and owned parts a C++ component can have)
    bool Remove(Obj& o, int c) {
        if (!c || c == o.transform) return false;   // Transform is permanent
        const int i = cl::IndexOf(o.comps, c, [](int s) { return s; });
        if (i < 0) return false;
        o.comps.erase(o.comps.begin() + i);
        return true;
    }
    // MoveComponent
    void Move(Obj& o, int c, int delta) {
        if (!c || c == o.transform || delta == 0) return;
        const int index = cl::IndexOf(o.comps, c, [](int s) { return s; });
        const int target = cl::MoveTarget(index, delta, int(o.comps.size()));
        if (target < 0) return;
        cl::MoveItem(o.comps, index, target);
        o.customOrder = true;
    }
    // ReorderComponents
    bool Reorder(Obj& o, const std::vector<int>& first) {
        const int r = cl::Reorder<int>(o.comps, o.transform, first, [](int s) { return s; });
        if (r < 0) return false;
        o.customOrder = true;
        return r == 1;
    }
    // RequiredBy
    int RequiredBy(const Obj& o, int c) const {
        if (!c || !anyRules) return 0;
        return cl::RequiredBy<int>(o.comps, c, [](int s) { return s; },
                                   [this](int s) { return compType[size_t(s)]; },
                                   [this](int t) { return RequirementsOf(t); });
    }
    // StripToTransform
    void Strip(Obj& o) {
        for (size_t i = o.comps.size(); i-- > 0;)
            if (o.comps[i] != o.transform) o.comps.erase(o.comps.begin() + long(i));
        o.destroyed = true;
    }
};

InputRandom rnd(0xC0B0A11FULL);
int bad = 0;
long long steps = 0;
// How often the interesting outcomes happened (the C++ side's answers), so the output shows they were reached.
long long addsMade = 0, addsReturned = 0, requiredAdds = 0, removed = 0, moved = 0, reordered = 0, blockers = 0;

bool Same(long long a, long long b, const char* name, int i) { return SameIntShown(a, b, name, i); }

bool SameList(Model& m, uint64_t h, uint64_t id, int i) {
    Obj* o = m.Find(id);
    const int n = o ? int(o->comps.size()) : 0;
    bool ok = Same(n, okay_cl_count(h, id), "count", i);
    if (!ok) return false;
    for (int k = 0; k < n; ++k) {
        ok = Same(o->comps[size_t(k)], okay_cl_at(h, id, k), "component", i) && ok;
        ok = Same(m.compType[size_t(o->comps[size_t(k)])], okay_cl_type_of(h, o->comps[size_t(k)]), "type", i) && ok;
    }
    ok = Same(o ? o->customOrder : false, okay_cl_custom_order(h, id), "custom order", i) && ok;
    return ok;
}

int Type(const Model& m) { return 1 + int(rnd.Below(uint32_t(m.bases.size() - 1))); }   // never Component itself

// A serial to name: often one of this object's, sometimes any, the Transform, or none.
int Serial(const Model& m, const Obj* o) {
    const uint32_t pick = rnd.Below(10);
    if (pick == 0) return 0;
    if (pick == 1) return int(rnd.Below(uint32_t(m.compType.size())));
    if (pick == 2 && o) return o->transform;
    if (o && !o->comps.empty()) return o->comps[rnd.Below(uint32_t(o->comps.size()))];
    return int(rnd.Below(uint32_t(m.compType.size())));
}

} // namespace

int main() {
    const uint64_t h = okay_cl_new();
    Model m;
    // Types: 14 more, each derived from one before it (Component, Transform or a later one).
    for (int k = 0; k < 14; ++k) {
        const int base = int(rnd.Below(uint32_t(m.bases.size())));
        const int t = m.AddType(base);
        if (okay_cl_add_type(h, base) != t) { std::printf("  type numbers out of step\n"); ++bad; }
    }
    for (int a = 0; a < int(m.bases.size()); ++a)
        for (int b = 0; b < int(m.bases.size()); ++b)
            if (!Same(m.IsA(a, b), okay_cl_is_a(h, a, b), "is a", a * 100 + b)) ++bad;

    std::vector<uint64_t> ids;
    const int objects = 300;
    int rulesSet = 0;
    for (int f = 0; f < objects; ++f) {
        // Now and then new rules, or none at all.
        const uint32_t rulePick = rnd.Below(6);
        if (rulePick == 0) {
            m.Clear();
            okay_cl_clear_rules(h);
        } else if (rulePick <= 2) {
            const int count = 1 + int(rnd.Below(4));
            for (int k = 0; k < count; ++k) {
                const int owner = Type(m);
                const int need = rnd.Below(8) == 0 ? kComponent : Type(m);
                ++rulesSet;
                if (!Same(m.AddRequirement(owner, need), okay_cl_add_requirement(h, owner, need), "add requirement", f)) ++bad;
            }
            if (rnd.Below(2) == 0) {
                const int owner = Type(m);
                m.SetUnique(owner);
                okay_cl_set_unique(h, owner);
            }
        }
        if (!Same(m.anyRules, okay_cl_any(h), "any rules", f)) ++bad;
        if (!Same((long long)m.generation, (long long)okay_cl_generation(h), "generation", f)) ++bad;

        const uint64_t id = m.Create();
        if (!Same((long long)id, (long long)okay_cl_create(h), "id", f)) ++bad;
        ids.push_back(id);
        bool ok = SameList(m, h, id, f);
        for (int s = 0; s < 60; ++s) {
            ++steps;
            // Mostly the new object; sometimes an older one (live, destroyed or freed) or an id never issued.
            uint64_t target = id;
            const uint32_t who = rnd.Below(10);
            if (who == 0) target = ids[rnd.Below(uint32_t(ids.size()))];
            else if (who == 1) target = id + 1 + rnd.Below(5);
            Obj* o = m.Find(target);
            const uint32_t op = rnd.Below(11);
            switch (op) {
            case 0: case 1: case 2: {   // add
                const int type = Type(m);
                const size_t before = m.compType.size();
                const int want = o ? m.AddComponent(*o, type) : 0;
                if (o && m.compType.size() == before) ++addsReturned;
                if (o && m.compType.size() > before) { ++addsMade; requiredAdds += (long long)(m.compType.size() - before - 1); }
                ok = Same(want, okay_cl_add_component(h, target, type), "add", f) && ok;
                break;
            }
            case 3: {   // get one
                const int type = rnd.Below(6) == 0 ? kComponent : Type(m);
                ok = Same(o ? m.GetComponent(*o, type) : 0, okay_cl_get_component(h, target, type), "get", f) && ok;
                break;
            }
            case 4: {   // get all, into a buffer that may be too small
                const int type = rnd.Below(6) == 0 ? kComponent : Type(m);
                const uint64_t room = rnd.Below(6);
                int32_t a[8] = {-7, -7, -7, -7, -7, -7, -7, -7}, b[8] = {-7, -7, -7, -7, -7, -7, -7, -7};
                const int na = o ? m.GetComponents(*o, type, a, room) : 0;
                ok = Same(na, okay_cl_get_components(h, target, type, b, room), "get all", f) && ok;
                for (int k = 0; k < 8; ++k) ok = Same(a[k], b[k], "get all item", f) && ok;
                break;
            }
            case 5: {   // remove
                const int c = Serial(m, o);
                const bool r = o ? m.Remove(*o, c) : false;
                removed += r;
                ok = Same(r, okay_cl_remove_component(h, target, c), "remove", f) && ok;
                break;
            }
            case 6: {   // move
                const int c = Serial(m, o);
                const int delta = int(rnd.Below(7)) - 3;
                if (o) {
                    const std::vector<int> was = o->comps;
                    m.Move(*o, c, delta);
                    moved += was != o->comps;
                }
                okay_cl_move_component(h, target, c, delta);
                break;
            }
            case 7: {   // reorder
                const int n = int(rnd.Below(6));
                std::vector<int> first;
                for (int k = 0; k < n; ++k) first.push_back(Serial(m, o));
                const bool r = o ? m.Reorder(*o, first) : false;
                reordered += r;
                ok = Same(r, okay_cl_reorder(h, target, first.data(), first.size()), "reorder", f) && ok;
                break;
            }
            case 8: {   // RequiredBy
                const int c = Serial(m, o);
                const int r = o ? m.RequiredBy(*o, c) : 0;
                blockers += r != 0;
                ok = Same(r, okay_cl_required_by(h, target, c), "required by", f) && ok;
                break;
            }
            case 9: {   // lookups
                ok = Same(o != nullptr, okay_cl_alive(h, target), "alive", f) && ok;
                break;
            }
            default: {   // the end of an object: destroyed, then sometimes freed
                if (rnd.Below(6) != 0) break;
                if (o) m.Strip(*o);
                okay_cl_strip(h, target);
                if (rnd.Below(2) == 0) { m.Forget(target); okay_cl_forget(h, target); }
                break;
            }
            }
            ok = SameList(m, h, target, f) && ok;
            ok = Same(m.Find(target) != nullptr, okay_cl_alive(h, target), "alive after", f) && ok;
        }
        if (!ok) ++bad;
    }
    // Everything at the end.
    bool ok = Same((long long)m.table.Count(), (long long)okay_cl_live_count(h), "live count", -1);
    ok = Same((long long)m.generation, (long long)okay_cl_generation(h), "generation", -1) && ok;
    long long components = 0;
    for (uint64_t id : ids) {
        ok = SameList(m, h, id, -1) && ok;
        if (Obj* o = m.Find(id)) components += (long long)o->comps.size();
    }
    if (!ok) ++bad;
    std::printf("component lists: %d objects, %lld steps, %d rules declared, %zu components made, %d differ\n", objects,
                steps, rulesSet, m.compType.size() - 1, bad);
    std::printf("at the end: %zu ids live, %lld components on live objects\n", m.table.Count(), components);
    std::printf("reached: %lld adds made (%lld more added first by rules), %lld adds that gave back one there already, "
                "%lld removed, %lld moved, %lld reordered, %lld RequiredBy answers that block\n",
                addsMade, requiredAdds, addsReturned, removed, moved, reordered, blockers);
    okay_cl_free(h);
    DifferTotal() += bad;
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
