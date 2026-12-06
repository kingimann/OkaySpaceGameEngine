#pragma once
// The inventory rules (stacking, merging, splitting, slot and weight limits, moves between bags, sorting, crafting
// exchanges, durability) as plain algorithms on any inventory type, so one C++ text serves two callers:
//   - the engine: okay::Inventory (Components/Inventory.hpp) and okay::InventoryOps (Inventory/InventoryOps.hpp)
//     call these with the real slots (item ids as strings, instance data, the ItemDatabase behind StackCap and
//     ItemWeight); the engine's own events (NotifyChanged, NotifyFull) are called at the same points as before, and
//     the network notices stay in InventoryOps.cpp, after these return, as before.
//   - the comparison test (tests/okayscript_compare/interop/inventory_compare.cpp): the same templates on plain
//     slots (items and instance data as small numbers), checked against the OkayScript port
//     (okayscript/engine/gameplay/inventory.okay) on the same inputs.
// The bodies were moved here unchanged from Inventory.hpp and InventoryOps.cpp (same tests, same order, same
// arithmetic); only the reads of the item database and the instance data go through the inventory type:
//   Inv::Empty(slot), Inv::Stackable(a, b)       as before
//   Inv::Unique(slot)                            slot.data.uid != 0
//   Inv::PlainData(slot)                         slot.data.Empty()
//   Inv::NoItem(item)                            item.empty()
//   Inv::Fill(slot, item, n)                     slot = {item, n, no instance data}
//   inv.StackCap(item), inv.ItemWeight(item, w)  the per-stack limit; the item's weight (false: no definition)
//   inv.NotifyChanged(), inv.NotifyFull(item, n) the inventory's events
// Results come back as a plain Result whose reason is a number (ReasonText gives the words InvResult always had).
// This header uses only the standard library, so the comparison test can include it. Our own code.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace okay {
namespace invlogic {

/// Why an operation was rejected or partial. ReasonText(n) is the text the engine's InvResult carries.
enum Reason : int {
    kReasonNone = 0, kBadSlot, kBadAmount, kSameSlot, kPastLastSlot, kEmptySlot, kUniqueMoveWhole, kStackFull,
    kTooHeavy, kDifferentItem, kStackTooBig, kNothingToSplit, kUniqueNoSplit, kNoEmptySlot, kNoRoomOtherSide,
    kNoRoomForRest, kDestinationFull, kDoesNotWear, kSingleWears, kNoMaxDurability, kAlreadyFull, kCappedAtMax,
    kMissingIngredients, kNoRoomForResult, kNoInventory, kReasonCount
};
inline const char* ReasonText(int r) {
    static const char* const text[kReasonCount] = {
        "", "bad slot", "bad amount", "same slot", "past the last slot", "empty slot", "unique items move whole",
        "stack full", "too heavy", "different item there", "stack too big for the other bag", "nothing to split",
        "unique items cannot be split", "no empty slot", "no room on the other side", "no room for the rest",
        "destination full", "item does not wear", "only a single item wears", "no maximum durability", "already full",
        "capped at the maximum", "missing ingredients", "no room for the result", "no inventory"};
    return r >= 0 && r < kReasonCount ? text[r] : "";
}

/// What an operation did: status 0 Ok, 1 Partial, 2 Rejected (InvResult::Status's order).
struct Result {
    int status = 2;
    int moved = 0;
    int reason = 0;
    int broke = 0;
};
inline Result Done(int n) { Result r; r.status = 0; r.moved = n; return r; }
inline Result Part(int n, int why) { Result r; r.status = 1; r.moved = n; r.reason = why; return r; }
inline Result No(int why) { Result r; r.reason = why; return r; }
inline bool IsOk(const Result& r) { return r.status != 2; }

constexpr int kMaxSlots = 4096;   // no UI or request may grow a bag past this many slots

/// ItemDatabase::StackLimit: the item's own stack size and the container's, the smaller one that is set (0 = none).
inline int StackLimit(int own, int container) {
    if (own > 0 && container > 0) return own < container ? own : container;
    return own > 0 ? own : container;
}
/// Inventory::StackCap from that limit: INT_MAX when neither is set, so counts never overflow.
inline long long StackCapOf(int limit) { return limit > 0 ? limit : 2147483647LL; }

// ---- The inventory component's own rules (Inventory.hpp) ------------------------------------------------------

template <class Inv>
int SlotsUsed(const Inv& inv) { int n = 0; for (const auto& s : inv.slots) if (!Inv::Empty(s)) ++n; return n; }

template <class Inv, class Item>
int Count(const Inv& inv, const Item& item) {
    long long total = 0;
    for (const auto& s : inv.slots) if (!Inv::Empty(s) && s.item == item && s.count > 0) total += s.count;
    return total > 2147483647LL ? 2147483647 : (int)total;
}

template <class Inv>
float TotalWeight(const Inv& inv) {
    float w = inv.wornWeight;
    for (const auto& s : inv.slots) {
        float each = 0.0f;
        if (!Inv::Empty(s)) if (inv.ItemWeight(s.item, each)) w += each * s.count;
    }
    return w;
}

template <class Inv>
bool OverWeight(const Inv& inv) { return inv.weightLimit > 0.0f && TotalWeight(inv) > inv.weightLimit + 1e-4f; }

template <class Inv, class Item>
int WeightFit(const Inv& inv, const Item& item, int n) {
    if (n <= 0) return 0;
    if (!inv.enforceWeight || inv.weightLimit <= 0.0f) return n;
    float each = 0.0f;
    inv.ItemWeight(item, each);
    if (!(each > 0.0f)) return n;
    const float room = inv.weightLimit + 1e-4f - TotalWeight(inv);
    if (!(room > 0.0f)) return 0;
    const float fit = std::floor(room / each);
    return fit < (float)n ? (int)fit : n;
}

template <class Inv, class Item>
int CanAdd(const Inv& inv, const Item& item, int n) {
    if (n <= 0 || Inv::NoItem(item)) return 0;
    n = WeightFit(inv, item, n);
    if (n <= 0) return 0;
    const long long cap = inv.StackCap(item);
    long long need = n, fit = 0;
    for (const auto& s : inv.slots) {                 // room in existing plain stacks
        if (need <= 0) break;
        if (Inv::Empty(s) || s.item != item || !Inv::PlainData(s)) continue;
        long long room = cap - s.count; if (room <= 0) continue;
        long long t = need < room ? need : room; fit += t; need -= t;
    }
    int used = SlotsUsed(inv), holes = 0;
    for (const auto& s : inv.slots) if (Inv::Empty(s)) ++holes;
    while (need > 0) {                            // then holes, then new slots up to capacity
        if (holes > 0) --holes;
        else if (used >= inv.capacity) break;
        ++used;
        long long put = need < cap ? need : cap; fit += put; need -= put;
    }
    return (int)fit;
}

/// Add up to `n` without notifying; returns the leftover that didn't fit.
template <class Inv, class Item>
int AddRaw(Inv& inv, const Item& item, int n) {
    if (n <= 0 || Inv::NoItem(item)) return n < 0 ? 0 : n;
    const int blocked = n - WeightFit(inv, item, n);   // over the enforced weight limit: stays out
    n -= blocked;
    const long long cap = inv.StackCap(item);
    for (auto& s : inv.slots) {                     // 1) top up existing plain stacks
        if (n <= 0) break;
        if (Inv::Empty(s) || s.item != item || !Inv::PlainData(s)) continue;
        long long room = cap - s.count; if (room <= 0) continue;
        int add = (long long)n < room ? n : (int)room;
        s.count += add; n -= add;
    }
    while (n > 0) {                             // 2) holes, then new slots, split by cap
        int put = (long long)n > cap ? (int)cap : n;
        typename Inv::Slot* dst = nullptr;
        for (auto& s : inv.slots) if (Inv::Empty(s)) { dst = &s; break; }   // reuse a hole
        if (!dst) {
            if (SlotsUsed(inv) >= inv.capacity) break;
            inv.slots.push_back(typename Inv::Slot{}); dst = &inv.slots.back();
        }
        Inv::Fill(*dst, item, put); n -= put;
    }
    return n + blocked;
}

/// Remove up to `n` without notifying; returns how many were still missing.
template <class Inv, class Item>
int RemoveRaw(Inv& inv, const Item& item, int n) {
    for (auto& s : inv.slots) {                     // drain across stacks (holes stay put)
        if (n <= 0) break;
        if (Inv::Empty(s) || s.item != item) continue;
        int take = s.count < n ? s.count : n;
        s.count -= take; n -= take;
        if (s.count <= 0) s = typename Inv::Slot{};
    }
    return n;
}

/// Inventory::AddPartial: add what fits, tell the inventory, return the leftover.
template <class Inv, class Item>
int AddPartial(Inv& inv, const Item& item, int n) {
    int leftover = AddRaw(inv, item, n);
    if (leftover != n) inv.NotifyChanged();
    if (leftover > 0) inv.NotifyFull(item, leftover);
    return leftover < 0 ? 0 : leftover;
}

/// Inventory::Add: all or nothing.
template <class Inv, class Item>
bool Add(Inv& inv, const Item& item, int n) {
    if (n <= 0 || Inv::NoItem(item)) return false;
    const int fits = CanAdd(inv, item, n);
    if (fits < n) { inv.NotifyFull(item, n - fits); return false; }
    AddRaw(inv, item, n);
    inv.NotifyChanged();
    return true;
}

/// Inventory::Remove: true when the full amount was removed.
template <class Inv, class Item>
bool Remove(Inv& inv, const Item& item, int n) {
    if (n <= 0) return false;
    int need = RemoveRaw(inv, item, n);
    if (need != n) inv.NotifyChanged();
    return need <= 0;
}

/// Inventory::Exchange: remove every `take` and add every `give`, or change nothing. Each list holds
/// {item, count} pairs (members .item and .count).
template <class Inv, class Stack>
bool Exchange(Inv& inv, const std::vector<Stack>& take, const std::vector<Stack>& give) {
    const auto saved = inv.slots;
    bool ok = true;
    for (const auto& t : take) if (t.count > 0 && RemoveRaw(inv, t.item, t.count) > 0) { ok = false; break; }
    if (ok) for (const auto& g : give) if (g.count > 0 && AddRaw(inv, g.item, g.count) > 0) { ok = false; break; }
    if (!ok) { inv.slots = saved; return false; }
    inv.NotifyChanged();
    return true;
}

// ---- The player's inventory operations (InventoryOps.cpp) ---------------------------------------------------

template <class Inv>
bool ValidSlot(const Inv* inv, int i) { return inv && i >= 0 && i < (int)inv->slots.size(); }
template <class Inv>
void TrimTail(Inv& inv) {   // drop trailing holes (positions before them stay); dup-allow: slots, not text
    while (!inv.slots.empty() && Inv::Empty(inv.slots.back())) inv.slots.pop_back();
}
template <class Inv>
void Notify(Inv* a, Inv* b) { if (a) a->NotifyChanged(); if (b && b != a) b->NotifyChanged(); }
template <class Inv>
int UsableSlots(const Inv& inv, int shown) { return inv.capacity > 0 ? inv.capacity : shown; }

template <class Inv, class Item>
float UnitWeight(const Inv& inv, const Item& item) {
    float w = 0.0f;
    return inv.ItemWeight(item, w) ? w : 0.0f;
}
/// Would `inv` still be within its enforced weight limit after losing `out` and gaining `in`?
template <class Inv>
bool WeightOk(const Inv& inv, float in, float out) {
    if (!inv.enforceWeight || inv.weightLimit <= 0.0f || in <= out) return true;
    return TotalWeight(inv) - out + in <= inv.weightLimit + 1e-4f;
}

template <class Inv>
Result Move(Inv* src, int si, Inv* dst, int di, int amount, int dstSlots) {
    using Slot = typename Inv::Slot;
    if (!ValidSlot(src, si) || !dst || di < 0) return No(kBadSlot);
    if (amount < 0) return No(kBadAmount);
    if (src == dst && si == di) return No(kSameSlot);
    int limit = dstSlots > 0 ? dstSlots : UsableSlots(*dst, 0);
    if (limit <= 0 || limit > kMaxSlots) limit = kMaxSlots;
    if (di >= limit) return No(kPastLastSlot);
    if (Inv::Empty(src->slots[si])) return No(kEmptySlot);
    const int have = src->slots[si].count;
    const int n = (amount == 0 || amount >= have) ? have : amount;
    if (n < have && Inv::Unique(src->slots[si])) return No(kUniqueMoveWhole);
    while ((int)dst->slots.size() <= di) dst->slots.push_back(Slot{});
    Slot& a = src->slots[si];   // (after the grow: src may be dst)
    Slot& b = dst->slots[di];
    const bool other = src != dst;
    int moved = 0;
    int why = kStackFull;
    if (Inv::Empty(b)) {
        int m = (int)std::min<long long>(n, dst->StackCap(a.item));   // the target's own stack limit
        if (other) { const int w = WeightFit(*dst, a.item, m); if (w < m) why = kTooHeavy; m = w; }
        if (m > 0 && m < have && Inv::Unique(a)) m = 0;
        if (m <= 0) { TrimTail(*dst); return No(why); }
        b = a; b.count = m; a.count -= m; moved = m;
    } else if (Inv::Stackable(b, a)) {
        const long long room = dst->StackCap(b.item) - b.count;
        long long m = std::min<long long>(n, room > 0 ? room : 0);
        if (other) { const int w = WeightFit(*dst, a.item, (int)m); if (w < m) why = kTooHeavy; m = w; }
        if (m <= 0) { TrimTail(*dst); return No(why); }
        moved = (int)m;
        b.count += moved; a.count -= moved;
    } else {
        if (n != have) { TrimTail(*dst); return No(kDifferentItem); }
        if (have > dst->StackCap(a.item) || b.count > src->StackCap(b.item)) { TrimTail(*dst); return No(kStackTooBig); }
        if (other && (!WeightOk(*dst, UnitWeight(*dst, a.item) * a.count, UnitWeight(*dst, b.item) * b.count) ||
                      !WeightOk(*src, UnitWeight(*src, b.item) * b.count, UnitWeight(*src, a.item) * a.count))) {
            TrimTail(*dst); return No(kTooHeavy);
        }
        std::swap(a, b); moved = n;
    }
    if (a.count <= 0) a = Slot{};
    TrimTail(*src); TrimTail(*dst);
    Notify(src, dst);
    return moved < n ? Part(moved, why) : Done(moved);
}

template <class Inv>
Result Split(Inv* inv, int i, int amount, int slots) {
    using Slot = typename Inv::Slot;
    if (!ValidSlot(inv, i) || Inv::Empty(inv->slots[i])) return No(kEmptySlot);
    if (amount < 1 || amount >= inv->slots[i].count) return No(kNothingToSplit);
    if (Inv::Unique(inv->slots[i])) return No(kUniqueNoSplit);
    const int limit = UsableSlots(*inv, slots);
    int to = -1;
    for (int k = 0; k < (int)inv->slots.size() && (limit <= 0 || k < limit); ++k)
        if (Inv::Empty(inv->slots[k])) { to = k; break; }
    if (to < 0) {
        if (limit > 0 && (int)inv->slots.size() >= limit) return No(kNoEmptySlot);
        to = (int)inv->slots.size();
        inv->slots.push_back(Slot{});
    }
    inv->slots[to] = inv->slots[i];   // same item and instance data
    inv->slots[to].count = amount;
    inv->slots[i].count -= amount;
    inv->NotifyChanged();
    return Done(amount);
}

template <class Inv>
Result QuickMove(Inv* inv, int from, int hotbar, int slots) {
    using Slot = typename Inv::Slot;
    if (!ValidSlot(inv, from) || Inv::Empty(inv->slots[from])) return No(kEmptySlot);
    const int n = hotbar < 1 ? 1 : hotbar, total = std::min(UsableSlots(*inv, slots), kMaxSlots);
    const int lo = (from < n) ? n : 0, hi = (from < n) ? total : std::min(n, total);
    while ((int)inv->slots.size() < hi) inv->slots.push_back(Slot{});
    Slot& s = inv->slots[from];
    const long long cap = inv->StackCap(s.item);
    int moved = 0;
    for (int k = lo; k < hi && !Inv::Empty(s); ++k) {   // top up matching stacks
        Slot& d = inv->slots[k];
        if (Inv::Empty(d) || !Inv::Stackable(d, s)) continue;
        const long long room = cap - d.count;
        if (room <= 0) continue;
        const int mv = (long long)s.count < room ? s.count : (int)room;
        d.count += mv; s.count -= mv; moved += mv;
        if (s.count <= 0) s = Slot{};
    }
    if (!Inv::Empty(s))                                   // the rest: first empty slot there
        for (int k = lo; k < hi; ++k)
            if (Inv::Empty(inv->slots[k])) { moved += s.count; std::swap(inv->slots[k], s); break; }
    const bool rest = !Inv::Empty(s);
    TrimTail(*inv);
    if (moved <= 0) return No(kNoRoomOtherSide);
    inv->NotifyChanged();
    return rest ? Part(moved, kNoRoomForRest) : Done(moved);
}

template <class Inv>
Result Transfer(Inv* from, int i, Inv* to) {
    using Slot = typename Inv::Slot;
    if (!ValidSlot(from, i) || !to || from == to) return No(kBadSlot);
    if (Inv::Empty(from->slots[i])) return No(kEmptySlot);
    if (!Inv::PlainData(from->slots[i])) {   // a one-off item (durability, uid, values) moves whole into a free slot
        const int limit = UsableSlots(*to, 0);
        int hole = -1;
        for (int k = 0; k < (int)to->slots.size(); ++k) if (Inv::Empty(to->slots[k])) { hole = k; break; }
        if (hole < 0) {
            if (limit > 0 && (int)to->slots.size() >= limit) return No(kDestinationFull);
            hole = (int)to->slots.size();
            to->slots.push_back(Slot{});
        }
        const int n = from->slots[i].count;
        if (WeightFit(*to, from->slots[i].item, n) < n) { TrimTail(*to); return No(kTooHeavy); }
        std::swap(to->slots[hole], from->slots[i]);
        TrimTail(*from);
        Notify(from, to);
        return Done(n);
    }
    const auto item = from->slots[i].item;
    const int have = from->slots[i].count;
    const int left = AddPartial(*to, item, have);
    if (left == have) return No(kDestinationFull);
    Slot& src = from->slots[i];
    src.count = left;
    if (src.count <= 0) src = Slot{};
    from->NotifyChanged();
    return left > 0 ? Part(have - left, kDestinationFull) : Done(have);
}

/// TransferAll / TransferMatching: `transfer(i)` is the caller's Transfer (the engine's sends its network notice).
template <class Inv, class TransferFn>
int TransferAll(Inv* from, Inv* to, TransferFn transfer) {
    if (!from || !to || from == to) return 0;
    int moved = 0;
    for (int i = 0; i < (int)from->slots.size(); ++i) {
        if (Inv::Empty(from->slots[i])) continue;
        const Result r = transfer(i);
        if (IsOk(r)) moved += r.moved;
    }
    return moved;
}
template <class Inv, class TransferFn>
int TransferMatching(Inv* from, Inv* to, TransferFn transfer) {
    if (!from || !to || from == to) return 0;
    int moved = 0;
    for (int i = 0; i < (int)from->slots.size(); ++i) {
        if (Inv::Empty(from->slots[i])) continue;
        if (Count(*to, from->slots[i].item) <= 0) continue;
        const Result r = transfer(i);
        if (IsOk(r)) moved += r.moved;
    }
    return moved;
}

/// SortByName: `less(itemA, itemB)` orders two items by their display names.
template <class Inv, class Less>
bool SortByName(Inv* inv, Less less) {
    using Slot = typename Inv::Slot;
    if (!inv) return false;
    std::vector<Slot> packed;
    for (const auto& s : inv->slots) {
        if (Inv::Empty(s)) continue;
        bool merged = false;
        for (auto& p : packed)
            if (Inv::Stackable(p, s) && (long long)p.count + s.count <= 2147483647LL) {
                p.count += s.count; merged = true; break;
            }
        if (!merged) packed.push_back(s);
    }
    std::vector<Slot> split;
    for (const auto& p : packed) {
        const long long cap = inv->StackCap(p.item);
        for (long long left = p.count; left > 0; left -= cap) {
            Slot part = p;
            part.count = (int)(left < cap ? left : cap);
            split.push_back(part);
        }
    }
    const std::size_t cap = inv->capacity > 0 ? (std::size_t)inv->capacity : 0;
    const std::size_t room = inv->slots.size() > cap ? inv->slots.size() : cap;
    if (split.size() > room) return false;
    std::stable_sort(split.begin(), split.end(), [&](const Slot& a, const Slot& b) { return less(a.item, b.item); });
    const std::size_t keep = std::max(inv->slots.size(), split.size());
    inv->slots.assign(keep, Slot{});
    for (std::size_t i = 0; i < split.size(); ++i) inv->slots[i] = split[i];
    inv->NotifyChanged();
    return true;
}

template <class Inv>
Result Drop(Inv* inv, int i, int n) {
    using Slot = typename Inv::Slot;
    if (!ValidSlot(inv, i) || Inv::Empty(inv->slots[i]) || n < 1) return No(kEmptySlot);
    Slot& s = inv->slots[i];
    const int take = std::min(n, s.count);
    s.count -= take;
    if (s.count <= 0) s = Slot{};
    inv->NotifyChanged();
    return Done(take);
}

/// InventoryOps::Craft: every `take` must be held, then Exchange.
template <class Inv, class Stack>
Result Craft(Inv* inv, const std::vector<Stack>& take, const std::vector<Stack>& give) {
    if (!inv) return No(kNoInventory);
    for (const auto& t : take) if (Count(*inv, t.item) < t.count) return No(kMissingIngredients);
    if (!Exchange(*inv, take, give)) return No(kNoRoomForResult);
    int n = 0;
    for (const auto& g : give) n += g.count;
    return Done(n);
}

// ---- Durability (InventoryOps::Wear, InventoryOps::Repair) on one slot's facts -------------------------------

/// Wear a slot down by `amount`. `durability` is the slot's (changed only when the result is Ok). moved is 1 when
/// the item reached 0 and broke (the caller empties the slot), else 0.
inline Result Wear(bool validSlot, bool empty, int count, float& durability, float amount) {
    if (!validSlot) return No(kBadSlot);
    if (empty) return No(kEmptySlot);
    if (!std::isfinite(amount) || amount < 0.0f) return No(kBadAmount);
    if (durability < 0.0f) return No(kDoesNotWear);
    if (count != 1) return No(kSingleWears);
    durability -= amount;
    return Done(durability <= 0.0f ? 1 : 0);
}

/// Repair a slot by `amount` up to `cap` (the definition's maxDurability; 0 when it has none).
inline Result Repair(bool validSlot, bool empty, int count, float& durability, float amount, float cap) {
    if (!validSlot) return No(kBadSlot);
    if (empty) return No(kEmptySlot);
    if (!std::isfinite(amount) || amount <= 0.0f) return No(kBadAmount);
    if (durability < 0.0f) return No(kDoesNotWear);
    if (count != 1) return No(kSingleWears);
    if (!(cap > 0.0f)) return No(kNoMaxDurability);
    if (durability >= cap) return No(kAlreadyFull);
    const float want = durability + amount;
    const bool clipped = want > cap;
    durability = clipped ? cap : want;
    return clipped ? Part(1, kCappedAtMax) : Done(1);
}

} // namespace invlogic
} // namespace okay
