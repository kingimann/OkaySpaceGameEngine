#include "okay/Inventory/InventoryOps.hpp"
#include "okay/Components/NetInventory.hpp"
#include "okay/Components/BuildMode.hpp"
#include "okay/Components/Consumables.hpp"
#include "okay/Components/Equipment.hpp"
#include "okay/Inventory/InventoryEvents.hpp"
#include "okay/Inventory/InventoryLogic.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace okay {
namespace InventoryOps {

// The rules themselves are in Inventory/InventoryLogic.hpp (shared with the OkayScript comparison test); these
// functions turn their results into InvResult and send the network notices, as before.
namespace {
bool ValidSlot(const Inventory* inv, int i) { return invlogic::ValidSlot(inv, i); }
void TrimTail(Inventory& inv) { invlogic::TrimTail(inv); }
InvResult ToInv(const invlogic::Result& r) {
    InvResult out;
    out.status = r.status == 0 ? InvResult::Status::Ok : r.status == 1 ? InvResult::Status::Partial : InvResult::Status::Rejected;
    out.moved = r.moved;
    out.reason = invlogic::ReasonText(r.reason);
    return out;
}
} // namespace

int UsableSlots(const Inventory& inv, int shown) { return invlogic::UsableSlots(inv, shown); }

namespace {
InvResult MoveImpl(Inventory* src, int si, Inventory* dst, int di, int amount, int dstSlots, bool notice) {
    const InvResult r = ToInv(invlogic::Move(src, si, dst, di, amount, dstSlots));
    if (r.Ok() && notice) NetInventory::NoticeMove(src, si, dst, di, amount, true);
    return r;
}
} // namespace

InvResult Move(Inventory* src, int si, Inventory* dst, int di, int amount, int dstSlots) {
    return MoveImpl(src, si, dst, di, amount, dstSlots, true);
}

InvResult Split(Inventory* inv, int i, int amount, int slots) {
    const InvResult r = ToInv(invlogic::Split(inv, i, amount, slots));
    if (r.Ok()) NetInventory::NoticeSplit(inv, i, amount, true);
    return r;
}

InvResult QuickMove(Inventory* inv, int from, int hotbar, int slots) {
    const InvResult r = ToInv(invlogic::QuickMove(inv, from, hotbar, slots));
    if (r.Ok()) NetInventory::NoticeQuick(inv, from, hotbar, true);
    return r;
}

InvResult Transfer(Inventory* from, int i, Inventory* to) {
    const InvResult r = ToInv(invlogic::Transfer(from, i, to));
    if (r.Ok()) NetInventory::NoticeTransfer(from, i, to, true);
    return r;
}

namespace {
invlogic::Result FromInv(const InvResult& r) {
    invlogic::Result out;
    out.status = r.status == InvResult::Status::Ok ? 0 : r.status == InvResult::Status::Partial ? 1 : 2;
    out.moved = r.moved;
    return out;
}
} // namespace

int TransferAll(Inventory* from, Inventory* to) {
    return invlogic::TransferAll(from, to, [&](int i) { return FromInv(Transfer(from, i, to)); });
}

int TransferMatching(Inventory* from, Inventory* to) {
    return invlogic::TransferMatching(from, to, [&](int i) { return FromInv(Transfer(from, i, to)); });
}

bool SortByName(Inventory* inv) {
    const ItemDatabase& db = ItemDatabase::Get();
    return invlogic::SortByName(inv, [&](const std::string& a, const std::string& b) {
        const ItemDefinition* da = db.Find(a), *dbb = db.Find(b);
        const std::string& na = da ? da->DisplayName() : a;
        const std::string& nb = dbb ? dbb->DisplayName() : b;
        return na < nb;
    });
}

InvResult Drop(Inventory* inv, int i, int n) {
    const InvResult r = ToInv(invlogic::Drop(inv, i, n));
    if (r.Ok()) NetInventory::NoticeDrop(inv, i, r.moved, true);
    return r;
}

static InvResult UseItem(Inventory* inv, int i, GameObject* user) {
    if (!ValidSlot(inv, i) || Inventory::Empty(inv->slots[i]) || !user) return InvResult::No("nothing to use");
    const std::string item = inv->slots[i].item;
    GameObject* root = user;
    while (root->transform && root->transform->Parent() && root->transform->Parent()->gameObject) root = root->transform->Parent()->gameObject;
    for (GameObject* g : {user, root}) {
        auto* c = g->GetComponent<Consumables>();
        if (c && c->Inv() == inv && c->Use(item)) return InvResult::Done(1);
    }
    const ItemDefinition* def = ItemDatabase::Get().Find(item);
    for (GameObject* g : {user, root})
        if (auto* bm = g->GetComponent<BuildMode>())
            for (int k = 0; k < (int)bm->palette.size(); ++k) {
                const std::string& n = bm->palette[k].name;
                if (n == item || (def && n == def->name)) { bm->SetActive(true); bm->SelectSlot(k); return InvResult::Done(0); }
            }
    if (def && def->equip != EquipSlot::None)   // wearable / weapon: put it on (main hand for a weapon)
        if (Equipment* eq = Equipment::Of(user)) return eq->EquipFrom(*inv, i);
    if (def) {   // a tool: using it wears it down
        const std::string w = def->Custom("wearPerUse");
        const float per = w.empty() ? 0.0f : (float)std::atof(w.c_str());
        if (per > 0.0f && std::isfinite(per)) {
            const InvResult wr = Wear(inv, i, per);
            if (!wr.Ok()) return wr;
            InvResult r = InvResult::Done(1);
            r.broke = wr.moved == 1;
            return r;
        }
    }
    return InvResult::No("nothing uses it");
}

InvResult Use(Inventory* inv, int i, GameObject* user) {
    const std::string item = ValidSlot(inv, i) ? inv->slots[i].item : std::string();
    const ItemDefinition* def = item.empty() ? nullptr : ItemDatabase::Get().Find(item);
    const InvResult r = UseItem(inv, i, user);
    if (r.Ok()) {
        InventoryEvents::Fire(inv->gameObject, "on_item_used", "OnItemUsed", {vs::VsValue(item)});
        if (!def || def->equip == EquipSlot::None) NetInventory::NoticeUse(inv, i, true);
    }
    return r;
}

InvResult Craft(Inventory* inv, const std::vector<Inventory::Stack>& take, const std::vector<Inventory::Stack>& give) {
    return ToInv(invlogic::Craft(inv, take, give));
}

InvResult Move(GridInventory* src, int index, GridInventory* dst, int x, int y, bool rotated) {
    if (!src || !dst || index < 0 || index >= (int)src->items.size()) return InvResult::No("bad item");
    const int before = src->items[index].count;
    const std::size_t srcCount = src->items.size();
    if (!src->MoveTo(index, *dst, x, y, rotated)) return InvResult::No("doesn't fit there");
    const InvResult r = src->items.size() < srcCount
        ? InvResult::Done(before)   // moved out / merged away
        : (src->items[index].count < before ? InvResult::Part(before - src->items[index].count, "stack full")
                                            : InvResult::Done(before));
    NetInventory::NoticeGridMove(src, index, dst, x, y, rotated, r.Ok());
    return r;
}

InvResult Split(GridInventory* inv, int index, int n) {
    if (!inv || inv->Split(index, n) < 0) return InvResult::No("no room to split");
    NetInventory::NoticeGridSplit(inv, index, n, true);
    return InvResult::Done(n);
}

InvResult ToGrid(Inventory* src, int si, GridInventory* dst, int x, int y, bool rotated, int amount) {
    if (!ValidSlot(src, si) || !dst) return InvResult::No("bad slot");
    if (amount < 0) return InvResult::No("bad amount");
    if (Inventory::Empty(src->slots[si])) return InvResult::No("empty slot");
    const Inventory::Slot slot = src->slots[si];
    const int have = slot.count;
    int n = (amount == 0 || amount >= have) ? have : amount;
    if (n < have && slot.data.uid != 0) return InvResult::No("unique items move whole");
    const ItemDefinition* def = ItemDatabase::Get().Def(slot.item);
    if (!def) return InvResult::No("unknown item");
    const int lim = ItemDatabase::Get().StackLimit(slot.item, dst->maxStack);
    if (lim > 0 && n > lim) { if (slot.data.uid != 0) return InvResult::No("stack too big for the grid"); n = lim; }
    // A scratch grid holds the lifted stack; the destination's own MoveTo decides where it
    // goes (bounds, overlap, merge, weight), so the rules are the grid's, not a copy of them.
    GridInventory tmp;
    const int side = std::max(1, std::max(def->gridW, def->gridH));
    tmp.cols = tmp.rows = side;
    tmp.maxStack = 0; tmp.enforceWeight = false; tmp.weightLimit = 0.0f;
    GridItem it{def->id, std::max(1, def->gridW), std::max(1, def->gridH), 0, 0, n, def->weight, slot.data};
    tmp.items.push_back(it);
    if (!tmp.MoveTo(0, *dst, x, y, rotated)) return InvResult::No("doesn't fit there");
    const int left = tmp.items.empty() ? 0 : tmp.items[0].count;
    const int moved = n - left;
    if (moved <= 0) return InvResult::No("doesn't fit there");
    src->slots[si].count -= moved;
    if (src->slots[si].count <= 0) src->slots[si] = Inventory::Slot{};
    TrimTail(*src);
    src->NotifyChanged();
    const int asked = (amount == 0 || amount >= have) ? have : amount;
    return moved < asked ? InvResult::Part(moved, "stack full") : InvResult::Done(moved);
}

InvResult FromGrid(GridInventory* src, int index, Inventory* dst, int di, int amount, int dstSlots) {
    if (!src || !dst || index < 0 || index >= (int)src->items.size() || di < 0) return InvResult::No("bad item");
    if (amount < 0) return InvResult::No("bad amount");
    const GridItem gi = src->items[index];
    if (gi.count < 1) return InvResult::No("bad item");
    const int n = (amount == 0 || amount >= gi.count) ? gi.count : amount;
    if (n < gi.count && gi.data.uid != 0) return InvResult::No("unique items move whole");
    if (di < (int)dst->slots.size() && !Inventory::Empty(dst->slots[di])) {
        Inventory::Slot probe; probe.item = gi.name; probe.count = 1; probe.data = gi.data;
        if (!Inventory::Stackable(dst->slots[di], probe)) return InvResult::No("different item there");
    }
    Inventory tmp;
    tmp.capacity = 1;
    Inventory::Slot lifted; lifted.item = gi.name; lifted.count = n; lifted.data = gi.data;
    tmp.slots.push_back(lifted);
    const InvResult r = MoveImpl(&tmp, 0, dst, di, 0, dstSlots, false);
    if (!r.Ok()) return r;
    src->items[index].count -= r.moved;
    if (src->items[index].count <= 0) src->RemoveAt(index);
    return r;
}

InvResult Wear(Inventory* inv, int i, float amount) {
    const bool valid = ValidSlot(inv, i);
    Inventory::Slot* s = valid ? &inv->slots[i] : nullptr;
    float durability = s ? s->data.durability : 0.0f;
    const invlogic::Result r = invlogic::Wear(valid, !s || Inventory::Empty(*s), s ? s->count : 0, durability, amount);
    if (!invlogic::IsOk(r)) return ToInv(r);
    s->data.durability = durability;
    if (r.moved == 1) *s = Inventory::Slot{};   // broke
    inv->NotifyChanged();
    return ToInv(r);
}

InvResult Repair(Inventory* inv, int i, float amount) {
    const bool valid = ValidSlot(inv, i);
    Inventory::Slot* s = valid ? &inv->slots[i] : nullptr;
    float durability = s ? s->data.durability : 0.0f;
    float cap = 0.0f;
    if (s && !Inventory::Empty(*s)) {   // (only read when the checks before it pass; reading has no effects)
        const ItemDefinition* def = ItemDatabase::Get().Find(s->item);
        const std::string mx = def ? def->Custom("maxDurability") : std::string();
        cap = mx.empty() ? 0.0f : (float)std::atof(mx.c_str());
    }
    const invlogic::Result r = invlogic::Repair(valid, !s || Inventory::Empty(*s), s ? s->count : 0, durability, amount, cap);
    if (!invlogic::IsOk(r)) return ToInv(r);
    s->data.durability = durability;
    inv->NotifyChanged();
    return ToInv(r);
}

} // namespace InventoryOps
} // namespace okay
