#include "okay/Components/RangedWeapon.hpp"
#include "okay/Combat/WeaponDefinition.hpp"
#include "okay/Combat/CombatLogic.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/Projectile3D.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Input/GameInput.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Math/Mathf.hpp"
#include "okay/Net/NetOwnership.hpp"
#include "okay/Physics/Physics3D.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include <algorithm>
#include <cmath>

namespace okay {

// The magazine, reload and fire timing are in Combat/CombatLogic.hpp (shared with the OkayScript comparison test);
// this file keeps the weapon lookup, the shot itself and the events. The state lives in the members.
namespace {
combatlogic::GunState Load(float cooldown, float reloadLeft, int mag, int reserve, int shots, bool ready, bool reloading,
                           bool infinite) {
    combatlogic::GunState g{};
    g.cooldown = cooldown; g.reloadLeft = reloadLeft; g.mag = mag; g.reserve = reserve; g.shots = shots;
    g.ready = ready; g.reloading = reloading; g.infinite = infinite;
    return g;
}
} // namespace
#define OKAY_GUN_LOAD Load(m_cooldown, m_reloadLeft, m_mag, m_reserve, m_shots, m_ready, m_reloading, m_infinite)
#define OKAY_GUN_STORE(g) do { m_cooldown = g.cooldown; m_reloadLeft = g.reloadLeft; m_mag = g.mag; m_reserve = g.reserve; \
    m_shots = g.shots; m_ready = g.ready != 0; m_reloading = g.reloading != 0; m_infinite = g.infinite != 0; } while (0)

RangedWeapon::Tune RangedWeapon::Current() const {
    Tune t;
    t.damage = damage;
    t.fireRate = fireRate;
    t.range = range;
    t.reload = reloadTime;
    t.knockback = knockback;
    t.spread = spread;
    t.projectileSpeed = projectileSpeed;
    t.magazine = magazine;
    t.reserve = reserve;
    t.hitscan = hitscan;
    t.projectile = projectile;
    const WeaponDefinition* w = FindWeapon(weapon, weaponFile);
    if (!w && weapon.empty() && weaponFile.empty()) w = WeaponForHolder(gameObject);
    if (w && w->kind == WeaponKind::Gun) {
        t.damage = w->damage;
        t.fireRate = w->fireRate;
        t.range = w->range;
        t.reload = w->reload;
        t.knockback = w->knockback;
        t.spread = w->spread;
        t.projectileSpeed = w->projectileSpeed;
        t.magazine = w->magazine;
        t.reserve = w->ammo;
        t.hitscan = w->hitscan;
        if (!w->projectile.empty()) t.projectile = w->projectile;
    }
    return t;
}

void RangedWeapon::Arm() {
    if (m_ready) return;
    const Tune t = Current();
    combatlogic::GunState g = OKAY_GUN_LOAD;
    combatlogic::GunArm(g, t.magazine, t.reserve);
    OKAY_GUN_STORE(g);
}

int RangedWeapon::Rounds() const {
    if (m_ready) return m_mag;
    const Tune t = Current();
    return std::max(0, t.magazine);
}

int RangedWeapon::Spare() const {
    if (!m_ready) return Current().reserve;
    return m_infinite ? -1 : m_reserve;
}

void RangedWeapon::Start() { Arm(); }

void RangedWeapon::FinishReload() {
    const Tune t = Current();
    combatlogic::GunState g = OKAY_GUN_LOAD;
    combatlogic::GunFinishReload(g, t.magazine);
    OKAY_GUN_STORE(g);
}

void RangedWeapon::Reload() {
    Arm();
    if (m_reloading) return;
    const Tune t = Current();
    combatlogic::GunState g = OKAY_GUN_LOAD;
    const int started = combatlogic::GunReload(g, t.magazine, t.reload);
    OKAY_GUN_STORE(g);
    if (started != 2) return;
    if (auto* sc = gameObject ? gameObject->GetComponent<ScriptComponent>() : nullptr)
        if (sc->VM()) sc->VM()->CallEvent("on_reload");
}

bool RangedWeapon::Shoot(const Tune& t) {
    if (!gameObject || !transform) return false;
    Scene* scene = gameObject->scene();
    if (!scene) return false;
    Vec3 dir = transform->Forward();
    const float len = dir.Magnitude();
    if (len < 1e-5f) dir = Vec3{0.0f, 0.0f, 1.0f};
    else dir = dir * (1.0f / len);
    const Vec3 origin = transform->Position() + Vec3{0.0f, muzzleHeight, 0.0f};
    if (!t.hitscan) {
        GameObject* bullet = nullptr;
        if (!t.projectile.empty()) {
            bullet = SceneSerializer::InstantiatePrefab(*scene, t.projectile, {});
            if (bullet && bullet->transform) bullet->transform->SetPosition(origin);
        }
        if (!bullet) bullet = scene->CreateGameObject("Bullet");
        if (bullet && bullet->transform) {
            if (t.projectile.empty()) bullet->transform->SetPosition(origin);
            Projectile3D* shot = bullet->GetComponent<Projectile3D>();
            if (!shot) shot = bullet->AddComponent<Projectile3D>();
            if (shot) {
                shot->velocity = dir * std::max(0.1f, t.projectileSpeed);
                shot->damage = t.damage;
                shot->impactForce = t.knockback;
                shot->owner = gameObject;
                shot->lifetime = t.range / std::max(0.1f, t.projectileSpeed);
            }
        }
        return bullet != nullptr;
    }
    const RaycastHit3D hit = scene->physics3D().Raycast(*scene, origin, dir, std::max(0.0f, t.range), gameObject);
    if (!hit.hit || !hit.gameObject) return true;   // the shot still left the gun
    ApplyCombatDamage(hit.gameObject, t.damage, origin, dir * t.knockback);
    return true;
}

bool RangedWeapon::Fire() {
    if (!gameObject || !transform) return false;
    Arm();
    if (m_reloading || m_cooldown > 0.0f) return false;
    const Tune t = Current();
    const int can = combatlogic::GunCanFire(OKAY_GUN_LOAD, t.fireRate, t.magazine);
    if (can == 0) return false;
    if (can == 1) {
        if (autoReload) Reload();
        if (auto* sc = gameObject->GetComponent<ScriptComponent>())
            if (sc->VM()) sc->VM()->CallEvent("on_empty");
        return false;
    }
    if (!Shoot(t)) return false;
    combatlogic::GunState g = OKAY_GUN_LOAD;
    const bool emptied = combatlogic::GunShot(g, t.fireRate, t.magazine);
    OKAY_GUN_STORE(g);
    if (Scene* scene = gameObject->scene())
        for (ActionList* al : scene->FindObjectsOfType<ActionList>()) al->ReceiveMessage("weapon_fire");
    if (auto* sc = gameObject->GetComponent<ScriptComponent>())
        if (sc->VM()) sc->VM()->CallEvent("on_fire");
    if (emptied && autoReload) Reload();
    return true;
}

void RangedWeapon::Update(float dt) {
    if (dt > 0.0f) {
        combatlogic::GunState g = OKAY_GUN_LOAD;
        // The weapon is looked up only when a reload may finish this frame (FinishReload did it then, as before).
        const bool finishing = m_reloading && m_reloadLeft - dt <= 0.0f;
        const bool reloaded = combatlogic::GunTick(g, dt, finishing ? Current().magazine : 0);
        OKAY_GUN_STORE(g);
        if (reloaded)
            if (auto* sc = gameObject ? gameObject->GetComponent<ScriptComponent>() : nullptr)
                if (sc->VM()) sc->VM()->CallEvent("on_reloaded");
    }
    if (!IsLocallyControlled(gameObject)) return;
    if (GameInputBlocked(gameObject ? gameObject->scene() : nullptr)) return;
    if (Input::UICaptured()) return;
    // "Reload" and "Fire" actions: these keys until the player rebinds them, then the new bindings.
    if (InputActions::ControlKeyDown("Reload", reloadKey)) Reload();
    const bool mouse = InputActions::ControlMouse("Fire", fireButton);
    const bool key = InputActions::ControlKey("Fire", fireKey);
    if (mouse || key) Fire();
}

} // namespace okay
