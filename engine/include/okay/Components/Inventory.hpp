#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Inventory/InventoryEvents.hpp"
#include "okay/Inventory/ItemDatabase.hpp"
#include "okay/Inventory/InventoryLogic.hpp"
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace okay {

/// A simple stacked item inventory (RPG bags, hotbars, loot). Items are referenced by
/// their ItemDatabase id and stack; a fixed number of `capacity` slots limits how many
/// distinct stacks fit. Add/Remove fire the sibling ScriptComponent's on_inventory_changed() so UI can
/// refresh. Pair with a Stats component for a basic RPG character.
class Inventory : public Behaviour {
public:
    struct Slot {
        std::string item;          ///< ItemDatabase id
        int count = 0;
        ItemInstanceData data;     ///< durability / uid / custom values (empty for plain items)
    };

    std::vector<Slot> slots;
    int capacity = 20;            // max distinct stacks
    int maxStack = 0;             // container-wide cap per stack (0 = none; the item definition's stack size still applies)
    float weightLimit = 0.0f;     // carry limit from the item definitions' weights (0 = none)
    /// When set (and weightLimit > 0), adds, crafting results and moves that would take the
    /// carried weight over the limit are refused / trimmed instead of only slowing the
    /// character. Off by default, so existing bags behave as before.
    bool  enforceWeight = false;
    bool  slowWhenOverWeight = false;   // controllers move at overWeightSpeed while over the limit
    float overWeightSpeed = 0.5f;
    /// Carry the contents into the next scene loaded with load_scene: the object with
    /// the same name there (usually the player) gets them.
    bool keepOnSceneLoad = false;
    /// Runtime: weight worn in a sibling Equipment, counted toward weightLimit (not saved).
    float wornWeight = 0.0f;

    /// C++ hooks: how many of an item came in / went out (by any route: Add, a drag, a
    /// chest move, crafting, ...), and what didn't fit when an add ran out of room. The
    /// same events reach this object's scripts (on_item_added / on_item_removed /
    /// on_inventory_full) and visual scripts (On Item Added / Removed / Inventory Full).
    std::function<void(const std::string& item, int count)> onItemAdded, onItemRemoved, onInventoryFull;

    void Start() override { if (!m_counted) Recount(m_counts); }

    /// Slots may be FIXED-POSITION: an empty stack (item == "" or count <= 0) is a
    /// reusable hole, so the UI can drag an item to any slot and leave a gap behind.
    static bool Empty(const Slot& s) { return s.item.empty() || s.count <= 0; }
    /// Can stack `b` merge into `a`? Same item and the same instance data.
    static bool Stackable(const Slot& a, const Slot& b) { return a.item == b.item && a.data.StacksWith(b.data); }
    /// What the shared rules (Inventory/InventoryLogic.hpp) ask of a slot and an item.
    static bool Unique(const Slot& s) { return s.data.uid != 0; }
    static bool PlainData(const Slot& s) { return s.data.Empty(); }
    static bool NoItem(const std::string& item) { return item.empty(); }
    static void Fill(Slot& s, const std::string& item, int n) { s.item = item; s.count = n; s.data = ItemInstanceData{}; }
    /// The item definition's weight per item; false (and `out` unchanged) when the item has no definition.
    bool ItemWeight(const std::string& item, float& out) const {
        const ItemDefinition* d = ItemDatabase::Get().Find(item);
        if (!d) return false;
        out = d->weight;
        return true;
    }
    /// Per-stack limit for `item` here: the smaller of maxStack and the item's own
    /// stack size (INT_MAX when neither is set, so counts never overflow).
    long long StackCap(const std::string& item) const {
        const int lim = ItemDatabase::Get().StackLimit(item, maxStack);
        return lim > 0 ? lim : 2147483647LL;
    }
    int SlotsUsed() const { return invlogic::SlotsUsed(*this); }
    bool IsFull() const { return SlotsUsed() >= capacity; }

    /// How many of `item` are held, across stacks (an item may span several once maxStack splits it). Summed in 64
    /// bits and held at INT_MAX: two full stacks used to overflow the int and read negative (#888 F8).
    int Count(const std::string& item) const { return invlogic::Count(*this, item); }
    bool Has(const std::string& item, int n = 1) const { return Count(item) >= n; }

    /// Weight carried: each stack's count × its item definition's weight.
    float TotalWeight() const { return invlogic::TotalWeight(*this); }
    bool OverWeight() const { return weightLimit > 0.0f && TotalWeight() > weightLimit + 1e-4f; }
    /// What a controller multiplies its speed by (1 unless slowWhenOverWeight and over).
    float SpeedFactor() const { return slowWhenOverWeight && OverWeight() ? overWeightSpeed : 1.0f; }
    /// SpeedFactor of the Inventory on `go` (1 when it has none) — the controllers' hook.
    static float SpeedFactorOf(const GameObject* go) {
        const Inventory* inv = go ? go->GetComponent<Inventory>() : nullptr;
        return inv ? inv->SpeedFactor() : 1.0f;
    }

    /// How many of `n` items the enforced weight limit still lets in (n when not enforced).
    int WeightFit(const std::string& item, int n) const { return invlogic::WeightFit(*this, item, n); }

    /// How many of `n` items would fit right now (a dry run; nothing changes).
    int CanAdd(const std::string& item, int n) const { return invlogic::CanAdd(*this, item, n); }

    /// Add as many of `n` as fit (tops up existing stacks, then holes / new slots,
    /// splitting by maxStack). Returns the LEFTOVER that didn't fit (0 = all added).
    int AddPartial(const std::string& item, int n) { return invlogic::AddPartial(*this, item, n); }

    /// Add `n` of an item — all or nothing: if they don't all fit, nothing changes
    /// and it returns false. (AddPartial adds what fits and reports the rest.)
    bool Add(const std::string& item, int n = 1) { return invlogic::Add(*this, item, n); }

    /// Remove up to `n` of an item; the slot becomes an empty hole when it drains
    /// (positions stay stable). Returns true if the full amount was removed.
    bool Remove(const std::string& item, int n = 1) { return invlogic::Remove(*this, item, n); }

    struct Stack { std::string item; int count = 0; };
    /// A recipe's inputs as Stacks, with repeated items summed ({wood,1},{wood,1}
    /// needs 2 wood). Works for any {item, count} ingredient type.
    template <class Ing>
    static std::vector<Stack> SumStacks(const std::vector<Ing>& inputs) {
        std::vector<Stack> t;
        for (const auto& in : inputs) {
            if (in.item.empty() || in.count <= 0) continue;
            bool merged = false;
            for (auto& x : t) if (x.item == in.item) { x.count += in.count; merged = true; break; }
            if (!merged) t.push_back({in.item, in.count});
        }
        return t;
    }
    /// Atomically remove `take` and add `give` (crafting, trades): either every
    /// removal and addition succeeds, or nothing changes and it returns false.
    /// Repeated items in a list are summed (two "wood x1" lines need 2 wood).
    bool Exchange(const std::vector<Stack>& take, const std::vector<Stack>& give) { return invlogic::Exchange(*this, take, give); }

    void Clear() { slots.clear(); NotifyChanged(); }

    /// Fire the sibling script's on_inventory_changed(). Every mutator calls this,
    /// including the UI's drag / split / sort / chest moves.
    /// Fires on_encumbered(true/false) too when going over / back under weightLimit,
    /// and on_item_added / on_item_removed for every item whose total changed.
    void NotifyChanged() {
        const bool over = OverWeight();
        const bool flipped = over != m_wasOver;
        m_wasOver = over;
        // What changed since the last notify (moves inside the bag change nothing).
        std::map<std::string, long long> now;
        Recount(now);
        std::vector<std::pair<std::string, long long>> delta;
        for (const auto& kv : now) {
            auto it = m_counts.find(kv.first);
            const long long was = it == m_counts.end() ? 0 : it->second;
            if (kv.second != was) delta.push_back({kv.first, kv.second - was});
        }
        for (const auto& kv : m_counts) if (!now.count(kv.first)) delta.push_back({kv.first, -kv.second});
        m_counts.swap(now);   // before firing: a handler may change the inventory again
        if (gameObject)
            if (auto* sc = gameObject->GetComponent<ScriptComponent>())
                if (sc->VM()) {
                    sc->VM()->CallEvent("on_inventory_changed");
                    if (flipped) sc->VM()->CallEventWith("on_encumbered", vs::VsValue(over));
                }
        for (const auto& d : delta) {
            const int n = (int)(d.second > 0 ? d.second : -d.second);
            if (d.second > 0) { if (onItemAdded) onItemAdded(d.first, n); }
            else if (onItemRemoved) onItemRemoved(d.first, n);
            InventoryEvents::Fire(gameObject, d.second > 0 ? "on_item_added" : "on_item_removed",
                                  d.second > 0 ? "OnItemAdded" : "OnItemRemoved", {vs::VsValue(d.first), vs::VsValue((float)n)});
        }
    }

    /// Report that `leftover` of `item` didn't fit (on_inventory_full). Add / AddPartial
    /// call it; so do moves into this inventory that only partly fit (pickups, chests).
    void NotifyFull(const std::string& item, int leftover) {
        if (onInventoryFull) onInventoryFull(item, leftover);
        InventoryEvents::Fire(gameObject, "on_inventory_full", "OnInventoryFull", {vs::VsValue(item), vs::VsValue((float)leftover)});
    }

private:
    bool m_wasOver = false;
    bool m_counted = false;
    std::map<std::string, long long> m_counts;   // item totals at the last notify

    void Recount(std::map<std::string, long long>& out) {
        out.clear();
        for (const auto& s : slots) if (!Empty(s)) out[s.item] += s.count;
        m_counted = true;
    }
};

} // namespace okay
