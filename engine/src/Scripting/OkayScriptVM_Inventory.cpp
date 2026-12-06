#include "OkayScriptVMInternal.hpp"

namespace okay {

void OkayScriptVM::Impl::RegisterInventoryBuiltins(BuiltinCtx& c) {
        auto& b = c.b;
        auto charSelf = c.charSelf;
        auto modelSelf = c.modelSelf;
        auto smSelf = c.smSelf;
        // ---- Inventory ----
        // Every inv_* / grid_* call works on the host's Inventory (on it or its root), or
        // on the named object's when the optional last argument names one. Item names
        // map to item ids through the item database (ids, old names and display names).
        auto invHost = [this]() -> GameObject* { return rt.host ? rt.host->gameObject : nullptr; };
        auto invObj = [invHost](std::vector<Value>& a, std::size_t k) -> GameObject* {
            GameObject* host = invHost();
            if (a.size() > k && host && host->scene()) return ResolveObject(host->scene(), a[k]);
            return host;
        };
        auto itemArg = [](std::vector<Value>& a, std::size_t k) -> std::string {
            return a.size() > k ? ItemDatabase::Get().Resolve(a[k].AsString()) : std::string();
        };
        auto intArg = [](std::vector<Value>& a, std::size_t k, int def) { return a.size() > k ? SafeInt(a[k].AsFloat()) : def; };
        // inv_add(item, n, who) -> how many did not fit: the shared Okay.Inventory.add_some (same arguments, object last).
        c.alias("inv_add", "Okay.Inventory.add_some");
        // The old inventory names take the same arguments as the shared Okay.Inventory entries (object last) and
        // answered yes / no as 1 / 0, which aliasNumberBool keeps.
        c.aliasNumberBool("inv_remove", "Okay.Inventory.take");        // all or nothing
        c.alias("inv_count", "Okay.Inventory.count");
        c.aliasNumberBool("inv_has", "Okay.Inventory.has");
        c.alias("inv_clear", "Okay.Inventory.empty_out");
        c.alias("inv_slot", "Okay.Inventory.slot");               // -> [item, count] ("" and 0 for a hole)
        c.aliasNumberBool("inv_set_slot", "Okay.Inventory.set_slot"); // count <= 0 or "" empties it
        c.alias("inv_capacity", "Okay.Inventory.capacity");
        c.alias("inv_selected", "Okay.Inventory.selected_item");
        c.alias("inv_select", "Okay.Inventory.select_slot");
        c.aliasNumberBool("inv_move", "Okay.Inventory.move_stack");  // (from, to, n = whole stack)
        c.alias("inv_transfer", "Okay.Inventory.give");             // (target, item, n) -> moved
        b["item_def"] = [itemArg](std::vector<Value>& a) -> Value {   // (id, field): a definition field or custom value
            const ItemDefinition* d = ItemDatabase::Get().Find(itemArg(a, 0));
            const std::string f = a.size() > 1 ? a[1].AsString() : std::string("name");
            if (!d) return Value{std::string()};
            if (f == "name") return Value{d->DisplayName()};
            if (f == "description") return Value{d->description};
            if (f == "icon") return Value{d->icon};
            if (f == "category") return Value{d->category};
            if (f == "weight") return Value{d->weight};
            if (f == "stack") return Value{(float)d->maxStack};
            if (f == "rarity") return Value{(float)d->rarity};
            if (f == "equip") return Value{std::string(EquipSlotName(d->equip))};
            if (f == "use") return Value{d->useAction};
            if (f == "prefab") return Value{d->worldPrefab};
            if (f == "width") return Value{(float)d->gridW};
            if (f == "height") return Value{(float)d->gridH};
            return Value{d->Custom(f)};
        };
        c.aliasNumberBool("equip", "Okay.Inventory.equip");           // (slot, item): from the bag
        c.aliasNumberBool("unequip", "Okay.Inventory.unequip");       // (slot): back into the bag
        c.alias("equipped", "Okay.Inventory.equipped");
        b["craft"] = [invHost, itemArg, intArg](std::vector<Value>& a) {   // (recipe output, times = 1)
            GameObject* g = invHost();
            auto* c = g ? g->GetComponent<Crafting>() : nullptr;
            return Value{c && c->Craft(itemArg(a, 0), std::max(1, intArg(a, 1, 1))) ? 1.0f : 0.0f};
        };
        b["can_craft"] = [invHost, itemArg](std::vector<Value>& a) {
            GameObject* g = invHost();
            auto* c = g ? g->GetComponent<Crafting>() : nullptr;
            return Value{c && c->CanCraft(itemArg(a, 0)) ? 1.0f : 0.0f};
        };
        c.alias("drop_item", "Okay.Inventory.drop");                  // (item, n = 1) -> how many dropped
        b["spawn_pickup"] = [invHost, itemArg, intArg](std::vector<Value>& a) {   // (item, n, x, y, z) -> object name
            GameObject* g = invHost();
            Scene* sc = g ? g->scene() : nullptr;
            const Vec3 p{a.size() > 2 ? a[2].AsFloat() : 0.0f, a.size() > 3 ? a[3].AsFloat() : 0.0f, a.size() > 4 ? a[4].AsFloat() : 0.0f};
            GameObject* pk = sc ? ItemPickup::Spawn(*sc, itemArg(a, 0), std::max(1, intArg(a, 1, 1)), {}, p) : nullptr;
            return Value{pk ? pk->name : std::string()};
        };
        b["loot_roll"] = [invObj](std::vector<Value>& a) {   // (table, target = host) -> items rolled
            GameObject* t = invObj(a, 1);
            if (a.empty() || !t) return Value{0.0f};
            Inventory* inv = ItemPickup::InventoryOf(t);
            auto* grid = t->GetComponent<GridInventory>();
            int n = 0;
            for (const auto& s : LootTable::Cached(a[0].AsString()).Roll(Random::Shared())) {
                n += s.count;
                int left = s.count;
                if (inv) left = inv->AddPartial(s.item, left);
                else if (grid) for (; left > 0 && grid->AddDefined(s.item, 1) >= 0; --left) {}
                if (left > 0 && t->scene() && t->transform) ItemPickup::Spawn(*t->scene(), s.item, left, {}, t->transform->Position());
            }
            return Value{(float)n};
        };
        // grid_add / grid_fits / grid_weight: the shared Okay.Inventory grid entries (same arguments, object last).
        c.alias("grid_add", "Okay.Inventory.grid_add");
        c.alias("grid_fits", "Okay.Inventory.grid_fits");
        c.alias("grid_weight", "Okay.Inventory.grid_weight");

        b["ik_set_pole"] = [this](std::vector<Value>& a) {
            Vec3 p{a.size() > 0 ? a[0].AsFloat() : 0.0f, a.size() > 1 ? a[1].AsFloat() : 0.0f, a.size() > 2 ? a[2].AsFloat() : 0.0f};
            if (GameObject* g = rt.host ? rt.host->gameObject : nullptr) {
                if (auto* l = g->GetComponent<LimbIK>())  { l->poleObject = nullptr; l->poleMode = LimbIK::PoleMode::World; l->pole = p - (l->upper ? l->upper->Position() : Vec3{0, 0, 0}); }
                if (auto* c = g->GetComponent<ChainIK>()) { c->poleObject = nullptr; c->poleMode = -1; c->usePole = true; c->pole = p; }
            }
            return Value{};
        };
        b["anim_prev_state"] = [smSelf](std::vector<Value>&) {
            AnimStateMachine* m = smSelf(); return Value{m ? m->Previous() : std::string{}};
        };
        b["anim_state_time"] = [smSelf](std::vector<Value>&) {
            AnimStateMachine* m = smSelf(); return Value{m ? m->StateTime() : 0.0f};
        };
        b["anim_normalized_time"] = [smSelf](std::vector<Value>&) {
            AnimStateMachine* m = smSelf(); return Value{m ? m->NormalizedTime() : 0.0f};
        };
        b["anim_goto"] = [smSelf](std::vector<Value>& a) {
            AnimStateMachine* m = smSelf();
            return Value{(m && !a.empty() && m->GoTo(a[0].AsString())) ? 1.0f : 0.0f};
        };
        b["anim_event"] = [charSelf, modelSelf](std::vector<Value>&) {
            if (Character* c = charSelf()) {
                std::string n = c->NextAnimEvent();
                if (!n.empty()) return Value{n};
            }
            ModelAnimator* m = modelSelf();       // imported-model clip events
            return Value{m ? m->NextAnimEvent() : std::string{}};
        };

        b["net_host"] = [this](std::vector<Value>& a) {
            NetworkManager* n = EnsureNet();
            std::uint16_t port = (std::uint16_t)(a.empty() ? 45000 : SafeInt(a[0].AsFloat()));
            return Value{(n && n->StartServer(port)) ? 1.0f : 0.0f};
        };
        b["net_join"] = [this](std::vector<Value>& a) {
            NetworkManager* n = EnsureNet();
            std::string host = a.empty() ? "127.0.0.1" : a[0].AsString();
            std::uint16_t port = (std::uint16_t)(a.size() < 2 ? 45000 : SafeInt(a[1].AsFloat()));
            return Value{(n && n->StartClient(host, port)) ? 1.0f : 0.0f};
        };
}

} // namespace okay
