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
        c.alias("item_def", "Okay.Inventory.item_info");            // (id, field): a definition field or custom value
        c.aliasNumberBool("equip", "Okay.Inventory.equip");           // (slot, item): from the bag
        c.aliasNumberBool("unequip", "Okay.Inventory.unequip");       // (slot): back into the bag
        c.alias("equipped", "Okay.Inventory.equipped");
        c.aliasNumberBool("craft", "Okay.Inventory.craft");           // (recipe output, times = 1)
        c.aliasNumberBool("can_craft", "Okay.Inventory.can_craft");
        c.alias("drop_item", "Okay.Inventory.drop");                  // (item, n = 1) -> how many dropped
        c.alias("spawn_pickup", "Okay.Inventory.spawn_pickup");     // (item, n, x, y, z) -> object name
        c.alias("loot_roll", "Okay.Inventory.roll_loot");           // (table, target = host) -> items rolled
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
