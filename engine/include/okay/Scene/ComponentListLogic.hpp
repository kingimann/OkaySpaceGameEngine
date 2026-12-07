#pragma once
// The pure rules behind GameObject's ids and component lists, moved here unchanged from GameObject.cpp and
// GameObject.hpp so the engine and the OkayScript comparison test (tests/okayscript_compare/interop/
// component_lists_compare.cpp) run the same text (docs/scripting/okayscript_systems_design.md section 93). Only the
// standard library: no scene, no components, no locks (the callers keep their mutexes and atomics).
// GameObject calls these with its own data; the port is okayscript/engine/scene/component_lists.okay. Our own code.
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okay::component_list {

/// The run-wide id table: ids from 1 up, never reused; an id is looked up until it is removed.
template <typename T>
class InstanceTable {
public:
    std::uint64_t Add(T* object) {
        const std::uint64_t id = m_next++;
        m_live[id] = object;
        return id;
    }
    void Remove(std::uint64_t id) { m_live.erase(id); }
    T* Find(std::uint64_t id) const {
        auto it = m_live.find(id);
        return it == m_live.end() ? nullptr : it->second;
    }
    std::size_t Count() const { return m_live.size(); }

private:
    std::unordered_map<std::uint64_t, T*> m_live;
    std::uint64_t m_next = 1;
};

/// RequireComponent's list for one owner type: false (nothing added) when it already names `req.type`.
template <typename Req>
bool AddRequirementTo(std::vector<Req>& list, Req req) {
    for (const auto& r : list) if (r.type == req.type) return false;   // already declared
    list.push_back(std::move(req));
    return true;
}

/// AddComponent's RequireComponent step for an `owner` type being added: each required type that the object does not
/// have yet (`has(r)` false) is added first (`add(r)`), unless that type is itself being added further up (`applying`,
/// the owners whose requirements are being added: A needs B needs A stops the loop).
template <typename Key, typename ReqsOf, typename Has, typename Add>
void ApplyRequirements(std::vector<Key>& applying, const Key& owner, ReqsOf reqsOf, Has has, Add add) {
    for (const auto& t : applying) if (t == owner) return;   // A needs B needs A: stop the loop
    const auto reqs = reqsOf(owner);
    if (reqs.empty()) return;
    applying.push_back(owner);
    for (const auto& r : reqs) {
        bool inProgress = false;   // that type is itself being added further up: it is coming
        for (const auto& t : applying) if (t == r.type) inProgress = true;
        if (!inProgress && !has(r)) add(r);
    }
    applying.pop_back();
}

/// The first other component in `list` whose type requires `component`'s type when no other component could still
/// provide it; else a null `P`. `ptr(item)` gives an item's component, `typeOf(p)` its type, `reqsOf(type)` its rules.
template <typename P, typename List, typename Ptr, typename TypeOf, typename ReqsOf>
P RequiredBy(const List& list, P component, Ptr ptr, TypeOf typeOf, ReqsOf reqsOf) {
    for (const auto& item : list) {
        P c = ptr(item);
        if (c == component) continue;
        for (const auto& r : reqsOf(typeOf(c)))
            if (r.type == typeOf(component)) {
                // Only blocks if no other component could still satisfy it.
                int providers = 0;
                for (const auto& o : list)
                    if (ptr(o) != component && typeOf(ptr(o)) == r.type) ++providers;
                if (providers == 0) return c;
            }
    }
    return P{};
}

/// The position of `p` in `list`, or -1.
template <typename P, typename List, typename Ptr>
int IndexOf(const List& list, P p, Ptr ptr) {
    for (int i = 0; i < static_cast<int>(list.size()); ++i)
        if (ptr(list[static_cast<std::size_t>(i)]) == p) return i;
    return -1;
}

/// MoveComponent's target for the item at `index` moved by `delta` in a list of `count` whose slot 0 is pinned (the
/// Transform); -1 when it does not move (not found, or the target is slot 0 or past the end).
inline int MoveTarget(int index, int delta, int count) {
    if (index < 0) return -1;
    const int target = index + delta;
    // Transform stays pinned at index 0; nothing else may occupy it.
    if (target < 1 || target >= count) return -1;
    return target;
}

/// Take the item at `index` out and put it back at `target`.
template <typename List>
void MoveItem(List& list, int index, int target) {
    auto owned = std::move(list[static_cast<std::size_t>(index)]);
    list.erase(list.begin() + index);
    list.insert(list.begin() + target, std::move(owned));
}

/// ReorderComponents: the items of `list` named in `first` (not null, not `pinned`, once each, members only) come
/// right after `pinned`, in that order; the rest follow in their old order. -1: `first` names none of them (nothing
/// changes); 0: it does, but the order is already that; 1: the list was rearranged.
template <typename P, typename List, typename Ptr>
int Reorder(List& list, P pinned, const std::vector<P>& first, Ptr ptr) {
    std::vector<P> want;   // this list's own items named in `first`, once each, never the pinned one
    for (P c : first) {
        if (!c || c == pinned) continue;
        bool seen = false;
        for (P w : want) if (w == c) { seen = true; break; }
        if (seen) continue;
        bool mine = false;
        for (const auto& own : list) if (ptr(own) == c) { mine = true; break; }
        if (mine) want.push_back(c);
    }
    if (want.empty()) return -1;
    std::vector<P> order;
    order.reserve(list.size());
    if (pinned) order.push_back(pinned);
    for (P w : want) order.push_back(w);
    for (const auto& c : list) {
        P p = ptr(c);
        if (p == pinned) continue;
        bool wanted = false;
        for (P w : want) if (w == p) { wanted = true; break; }
        if (!wanted) order.push_back(p);
    }
    bool changed = false;
    for (std::size_t i = 0; i < order.size(); ++i) if (order[i] != ptr(list[i])) { changed = true; break; }
    if (!changed) return 0;
    List next;
    next.reserve(list.size());
    for (P o : order)
        for (auto& c : list)
            if (ptr(c) == o) { next.push_back(std::move(c)); break; }
    list.swap(next);
    return 1;
}

/// Where a component lookup starts: 0 when the type asked for could be the Transform itself (Transform or a type it
/// derives from), else past the Transform when it is first.
inline std::size_t FirstToSearch(bool typeCanBeTransform, bool firstIsTransform) {
    if (typeCanBeTransform) return 0;
    return firstIsTransform ? 1 : 0;
}

} // namespace okay::component_list
