#include "okay/Input/GameInput.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputLogic.hpp"
#include "okay/Components/Seat.hpp"
#include "okay/Components/BuildMode.hpp"
#include "okay/Components/Character.hpp"
#include "okay/Net/NetOwnership.hpp"
#include "okay/Components/InventoryUI.hpp"
#include "okay/Components/GridInventory.hpp"
#include "okay/Components/ChestInventory.hpp"
#include "okay/Components/CraftingStation.hpp"
#include "okay/Components/InventoryPlayer.hpp"
#include "okay/Components/ItemPickup.hpp"
#include "okay/Components/HoldPrompt.hpp"
#include "okay/Components/ProceduralObjectHolding.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIModal.hpp"
#include "okay/Components/DialogueRunner.hpp"
#include "okay/Components/SettingsScreen.hpp"
#include "okay/Components/EventSystem.hpp"
#include "okay/Components/SequencePlayer.hpp"
#include "okay/Components/Minimap.hpp"
#include <vector>

// The decisions (in which order the block reasons are asked, the Interact action's bindings, who owns a key) are in
// okay/Input/InputLogic.hpp: in OkayScript in an engine built with OKAY_OKAYSCRIPT_INPUT (okayscript/engine/input/input.okay),
// otherwise its C++ versions. This file answers the scene questions, reads the devices and gathers the facts.
namespace okay {
namespace {

template <class T>
bool Any(const Scene* scene, bool (*pred)(const T*)) {
    if (!scene) return false;
    for (const T* c : scene->FindObjectsOfType<T>())
        if (c && pred(c)) return true;
    return false;
}

bool BagOpen(const InventoryUI* ui) { return ui && ui->enabled && ui->open; }
bool GridOpen(const GridInventory* g) { return g && g->enabled && g->open; }
bool ChestOpen(const ChestInventory* c) { return c && c->enabled && c->open; }
bool CraftOpen(const CraftingStation* c) { return c && c->enabled && c->open; }
bool FieldOn(const UIInputField* f) { return f && f->enabled && f->focused && f->gameObject && f->gameObject->active; }
bool MapOpen(const Minimap* m) { return m && m->enabled && m->fullscreen; }

bool PointerOnUI(const Scene* scene) {
    if (!scene) return false;
    const bool click = Input::GetMouseButton(0) || Input::GetMouseButton(1) || Input::GetMouseButton(2);
    if (!click) return false;
    Scene& sc = const_cast<Scene&>(*scene);
    // The scene's Event System can let world clicks through its UI ("Block world clicks" off).
    if (EventSystem* es = SceneEventSystem(sc); es && es->enabled && !es->blockWorldClicks) return false;
    return UIRaycast(sc, Input::MousePosition()) != nullptr;
}

// The Interact action's bindings as the decisions read them (none when there is no such action). Up to 16 without the
// heap (an action has a handful).
struct InteractBindings {
    inputlogic::UseBinding small[16];
    std::vector<inputlogic::UseBinding> big;
    const inputlogic::UseBinding* list = small;
    long long count = 0;
    InteractBindings() {
        const InputActions::Action* a = InputActions::Find("Interact");
        if (!a) return;
        inputlogic::UseBinding* out = small;
        if (a->bindings.size() > 16) {
            big.resize(a->bindings.size());
            out = big.data();
            list = out;
        }
        for (const InputBinding& b : a->bindings) {
            inputlogic::UseBinding u{inputlogic::kBindOther, b.code, b.player};
            if (b.kind == InputBinding::Kind::Key) u.kind = inputlogic::kBindKey;
            else if (b.kind == InputBinding::Kind::Mouse) u.kind = inputlogic::kBindMouse;
            else if (b.kind == InputBinding::Kind::PadButton) u.kind = inputlogic::kBindPad;
            out[count++] = u;
        }
    }
    InteractBindings(const InteractBindings&) = delete;
    InteractBindings& operator=(const InteractBindings&) = delete;
    const inputlogic::UseBinding* data() const { return list; }
    long long size() const { return count; }
};

// One device read: a binding's key, mouse button or controller button (`what` 0 held, 1 pressed this frame, 2 released
// this frame), or a component's own key pressed this frame.
bool ReadDevice(int device, int what, int code, int player) {
    switch (device) {
    case inputlogic::kBindKey: {
        const char k = (char)code;
        return what == 0 ? Input::GetKeyGameExact(k) : what == 1 ? Input::GetKeyDownGameExact(k) : Input::GetKeyUp(k);
    }
    case inputlogic::kBindMouse:
        return what == 0 ? Input::GetMouseButton(code) : what == 1 ? Input::GetMouseButtonDown(code) : Input::GetMouseButtonUp(code);
    case inputlogic::kBindPad:
        return what == 0 ? Input::GetGamepadButton(code, player) : what == 1 ? Input::GetGamepadButtonDown(code, player)
                                                                 : Input::GetGamepadButtonUp(code, player);
    case inputlogic::kReadPlainKeyDown:
        return Input::GetKeyDown((char)code);
    default:
        return false;
    }
}

bool InteractRead(int what, bool pads = true) {
    const InteractBindings b;
    return inputlogic::InteractRead(b.data(), b.size(), what, pads, ReadDevice);
}

} // namespace

bool InteractPressed() { return InteractRead(inputlogic::kPressed); }
bool InteractHeld() { return InteractRead(inputlogic::kHeld); }
bool InteractReleased() { return InteractRead(inputlogic::kReleased); }

bool IsInteractKey(char key) {
    if (!key) return false;
    const InteractBindings b;
    return inputlogic::IsInteractKey(b.data(), b.size(), key);
}

bool UseKeyDown(char componentKey, bool pads) {
    if (!componentKey) return false;
    const InteractBindings b;
    return inputlogic::UseKeyDown(componentKey, pads, b.data(), b.size(), ReadDevice);
}

bool UseKeyIs(char componentKey, char key) {
    if (!componentKey || !key) return false;
    const InteractBindings b;
    return inputlogic::UseKeyIs(componentKey, key, b.data(), b.size());
}

std::string UseKeyName(char componentKey) {
    if (componentKey == kInteractDefaultKey)
        if (const InputActions::Action* a = InputActions::Find("Interact")) {
            const InteractBindings b;
            const long long i = inputlogic::UseKeyNameBinding(componentKey, b.data(), b.size());
            if (i >= 0) return a->bindings[(size_t)i].Label();
        }
    return Input::KeyName(componentKey);
}

const char* GameInputBlockReason(const Scene* scene, unsigned mask) {
    using namespace inputlogic;
    // The scene's answer to one reason; asked in the decision's order, only for reasons in `mask`, until one holds.
    auto probe = [scene](int reason) -> bool {
        switch (reason) {
        case kReasonPause: return Game::Paused();
        case kReasonBag: return Any<InventoryUI>(scene, BagOpen) || Any<GridInventory>(scene, GridOpen);
        case kReasonChest: return Any<ChestInventory>(scene, ChestOpen);
        case kReasonCraft: return Any<CraftingStation>(scene, CraftOpen);
        case kReasonText: return Any<UIInputField>(scene, FieldOn);
        case kReasonModal: return scene && (UIModal::Top(scene) != nullptr || SettingsScreen::AnyOpen(scene));
        case kReasonDialogue: return scene && DialogueRunner::ActiveIn(const_cast<Scene*>(scene));
        case kReasonSequence: return scene && SequencePlayer::AnyLocksInput(*scene);
        case kReasonMap: return Any<Minimap>(scene, MapOpen);
        case kReasonPointer: return PointerOnUI(scene);
        default: return false;
        }
    };
    return ReasonName(inputlogic::BlockReason(mask, probe));
}

bool GameInputBlocked(const Scene* scene, unsigned mask) {
    return GameInputBlockReason(scene, mask)[0] != '\0';
}

bool InteractClaimsKey(const Scene* scene, char key) {
    if (!scene || !key) return false;
    inputlogic::ClaimFacts f{};
    f.key = key;
    f.nearest = InventoryInteractable::Nearest(scene, key) != nullptr;
    GameObject* player = FindInventoryPlayer(scene);
    const Vec3 at = (player && player->transform) ? player->transform->Position() : Vec3{};
    f.atX = at.x; f.atY = at.y; f.atZ = at.z;
    f.havePlayer = player && player->transform;
    std::vector<inputlogic::HoldFact> holds;
    std::vector<inputlogic::PickupFact> pickups;
    if (!f.nearest) {
        for (const HoldPrompt* h : scene->FindObjectsOfType<HoldPrompt>()) {
            if (!h || !h->enabled || !h->gameObject) continue;
            const auto* hold = h->gameObject->GetComponent<ProceduralObjectHolding>();
            if (!hold || !hold->IsHolding()) continue;
            holds.push_back({h->dropKey, h->altDropKey});
        }
        if (f.havePlayer)
            for (const ItemPickup* pk : scene->FindObjectsOfType<ItemPickup>()) {
                if (!pk || !pk->enabled) continue;
                inputlogic::PickupFact p{};
                const GameObject* go = pk->gameObject;
                p.usable = go && go->active && go->transform;
                if (p.usable) {
                    const Vec3 pos = go->transform->Position();
                    p.x = pos.x; p.y = pos.y; p.z = pos.z;
                }
                p.range = pk->interactRange;
                p.interactKey = pk->interactKey;
                p.held = pk->Held();
                pickups.push_back(p);
            }
    }
    const InteractBindings b;
    return inputlogic::InteractClaimsKey(f, holds.data(), (long long)holds.size(), pickups.data(), (long long)pickups.size(),
                                         b.data(), b.size());
}

bool LeanKeyTaken(const Scene* scene, char key, const GameObject* who) {
    if (!scene || !key) return false;
    inputlogic::LeanFacts f{};
    f.key = key;
    f.claimed = InteractClaimsKey(scene, key);
    f.haveWho = who != nullptr;
    const InteractBindings b;
    std::vector<signed char> buildKeys;
    std::vector<inputlogic::SeatFact> seats;
    std::vector<int> toggles;
    if (!f.claimed) {
        // Build mode's own keys (X deletes, R turns, ...) are not leans while it is on.
        for (const BuildMode* bm : scene->FindObjectsOfType<BuildMode>()) {
            if (!bm || !bm->Active()) continue;
            const BuildBindings& k = bm->bindings;
            for (char c : {k.toggle, k.removeKey, k.rotate, k.move, k.duplicate, k.link, k.undo, k.redo, k.nextItem, k.prevItem})
                buildKeys.push_back((signed char)c);
        }
        // A seat in this player's reach, or the one this player sits on, takes the Interact key.
        if (inputlogic::IsInteractKey(b.data(), b.size(), key))
            for (const Seat* s : scene->FindObjectsOfType<Seat>()) {
                if (!s || !s->enabled) continue;
                inputlogic::SeatFact st{};
                const GameObject* on = s->Occupant();
                st.useRadius = s->useRadius;
                st.playerInRange = s->playerInRange;
                if (who) {
                    st.occupantIsWho = on == who;
                    st.measurable = who->transform && s->transform;
                    if (st.measurable) {
                        const Vec3 w = who->transform->Position(), sit = s->SitWorld();
                        st.whoX = w.x; st.whoY = w.y; st.whoZ = w.z;
                        st.sitX = sit.x; st.sitY = sit.y; st.sitZ = sit.z;
                    }
                } else {
                    st.occupantLocal = on && on->GetComponent<Character>() && IsLocallyControlled(on);
                }
                seats.push_back(st);
            }
        f.keyDown = Input::GetKeyDown(key);
        if (f.keyDown) {
            for (const InventoryUI* ui : scene->FindObjectsOfType<InventoryUI>())
                if (ui && ui->enabled) toggles.push_back(ui->toggleKey);
            for (const GridInventory* g : scene->FindObjectsOfType<GridInventory>())
                if (g && g->enabled) toggles.push_back(g->toggleKey);
        }
    }
    return inputlogic::LeanKeyTaken(f, buildKeys.data(), (long long)buildKeys.size(), b.data(), b.size(), seats.data(),
                                    (long long)seats.size(), toggles.data(), (long long)toggles.size());
}

} // namespace okay
