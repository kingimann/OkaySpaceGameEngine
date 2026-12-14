#pragma once
// The combat maths as plain functions on plain numbers, in one C++ text with two callers:
//   - the engine: HealthStat::ApplyDamage and Heal (Components/SurvivalComponents.hpp), SurvivalStats::Damage
//     (Components/SurvivalStats.hpp), SaneDamage (Components/Damage.hpp), WeaponBook's clean-up and checks
//     (Combat/WeaponBook.cpp), the Melee Attacker's swing, combo and reach (Components/MeleeAttacker.cpp) and the
//     Ranged Weapon's magazine, reload and fire timing (Components/RangedWeapon.cpp). They keep the scene walks,
//     the component reads and writes and the events, and hand these their numbers.
//   - the comparison test (tests/okayscript_compare/interop/combat_compare.cpp), which checks the OkayScript port
//     (okayscript/engine/gameplay/combat.okay) against these on the same inputs, bit for bit for the floats.
// The bodies were moved here unchanged from those files (same tests, same order, same float operations). Only the
// cone's cosine is computed by the caller (std::cos of the arc, as before): it is the C library's, which the
// OkayScript side does not have bit for bit. This header uses only Math/Mathf.hpp and the standard library, so the
// comparison test can include it. Our own code.
#include "okay/Math/Mathf.hpp"
#include <algorithm>
#include <cmath>

namespace okay {
namespace combatlogic {

// ---- Damage and healing -----------------------------------------------------------------------------------------

/// A damage amount that makes sense: NaN and zero or negative amounts give 0 (no damage); an infinite amount is a
/// huge but finite one (it kills, and does no further harm).
inline float SaneDamage(float a) {
    if (std::isnan(a) || !(a > 0.0f)) return 0.0f;
    return std::isinf(a) ? 3.0e38f : a;
}

/// A Health Stat's numbers that one hit reads and changes.
struct HealthHit {
    float health;
    float armor, equipArmor, resistance, minDamage;
    float typeRes;        ///< the resistance to this hit's kind (ResistanceTo)
    float amount;         ///< as asked (SaneDamage is applied here)
    unsigned char blocked;  ///< dead, god mode, i-frames or a dodge: the hit does nothing
    // Results:
    unsigned char took, killed, pad;
    float dealt;          ///< health really lost
    float sane;           ///< the amount after SaneDamage (what the event reports)
};

/// HealthStat::ApplyDamage's arithmetic: false (nothing changed) when blocked, nothing to deal, or immune.
inline bool HealthDamage(HealthHit& h) {
    const float amount = SaneDamage(h.amount);
    h.sane = amount;
    h.took = 0;
    h.killed = 0;
    h.dealt = 0.0f;
    if (h.blocked || amount <= 0.0f) return false;
    const float typeRes = h.typeRes;
    if (typeRes >= 1.0f) return false;   // immune to this kind: no i-frames, regen delay, listeners or flinch
    float dmg = Mathf::Max(0.0f, amount - (h.armor + h.equipArmor));
    dmg *= (1.0f - Mathf::Clamp01(h.resistance));
    dmg *= (1.0f - typeRes);
    if (dmg < h.minDamage) dmg = Mathf::Min(h.minDamage, amount);   // mitigation never fully nullifies a hit
    const float before = h.health;
    h.health -= dmg;
    h.dealt = Mathf::Max(0.0f, before - Mathf::Max(0.0f, h.health));
    h.killed = h.health <= 0.0f;
    h.took = 1;
    return true;
}

/// SurvivalStats::Damage's arithmetic (no per-kind resistance, no minimum).
inline bool SurvivalDamage(HealthHit& h) {
    const float amount = SaneDamage(h.amount);
    h.sane = amount;
    h.took = 0;
    h.killed = 0;
    h.dealt = 0.0f;
    if (h.blocked || amount <= 0.0f) return false;
    float dmg = Mathf::Max(0.0f, amount - (h.armor + h.equipArmor)) * (1.0f - Mathf::Clamp01(h.resistance));
    const float before = h.health;
    h.health -= dmg;
    h.dealt = Mathf::Max(0.0f, before - Mathf::Max(0.0f, h.health));
    h.killed = h.health <= 0.0f;
    h.took = 1;
    return true;
}

/// HealthStat::Heal: the health after healing `a` (SaneHeal applied; unchanged when dead or nothing to heal).
inline float HealthHeal(float health, float maxHealth, float overhealMax, bool dead, float a) {
    a = SaneDamage(a);
    if (dead || a <= 0.0f) return health;
    return Mathf::Min(maxHealth + Mathf::Max(0.0f, overhealMax), health + a);
}

/// HealthStat::SetResistance: the stored value for `r` (false: not finite, nothing stored).
inline bool ResistanceValue(float r, float& out) {
    if (!std::isfinite(r)) return false;
    out = Mathf::Clamp(r, -1.0f, 1.0f);
    return true;
}

// ---- Weapon definitions (WeaponBook) ---------------------------------------------------------------------------

inline float Finite(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

/// WeaponBook's clean-up of one weapon's numbers. W has WeaponDefinition's number fields.
template <class W>
void Sanitize(W& w) {
    w.damage = std::max(0.0f, Finite(w.damage, 0.0f));
    w.range = std::max(0.0f, Finite(w.range, 0.0f));
    w.knockback = std::max(0.0f, Finite(w.knockback, 0.0f));
    w.swingTime = std::max(0.0f, Finite(w.swingTime, 0.0f));
    w.arc = std::max(0.0f, std::min(360.0f, Finite(w.arc, 120.0f)));
    w.hitStart = std::max(0.0f, Finite(w.hitStart, 0.0f));
    w.hitEnd = std::max(0.0f, Finite(w.hitEnd, 0.0f));
    w.combo = std::max(1, std::min(w.combo, 20));
    w.comboWindow = std::max(0.0f, Finite(w.comboWindow, 0.0f));
    w.comboScale = Finite(w.comboScale, 0.0f);
    w.hitboxWidth = std::max(0.0f, Finite(w.hitboxWidth, 0.0f));
    w.hitboxHeight = std::max(0.0f, Finite(w.hitboxHeight, 0.0f));
    w.hitboxDepth = std::max(0.0f, Finite(w.hitboxDepth, 0.0f));
    w.fireRate = std::max(0.0f, Finite(w.fireRate, 0.0f));
    w.magazine = std::max(0, std::min(w.magazine, 100000));
    if (w.ammo < -1) w.ammo = -1;
    w.ammo = std::min(w.ammo, 1000000);
    w.reload = std::max(0.0f, Finite(w.reload, 0.0f));
    w.spread = std::max(0.0f, Finite(w.spread, 0.0f));
    w.projectileSpeed = std::max(0.0f, Finite(w.projectileSpeed, 0.0f));
}

/// WeaponBook::Issues's number checks, as bits in the order it reports them: 1 a melee hit window that closes
/// before it opens, 2 a gun that cannot fire, 4 a gun with no spare rounds and no reload time.
template <class W>
int WeaponIssues(const W& w, bool gun) {
    int bits = 0;
    if (!gun && w.swingTime > 0.0f && w.hitEnd <= w.hitStart) bits |= 1;
    if (gun && !(w.fireRate > 0.0f)) bits |= 2;
    if (gun && w.magazine > 0 && !(w.reload > 0.0f) && w.ammo == 0) bits |= 4;
    return bits;
}

// ---- Melee Attacker ---------------------------------------------------------------------------------------------

/// A swing's numbers (the attacker's own, or its weapon's).
struct MeleeTiming {
    float damage, recovery, swing, hitStart, hitEnd, comboWindow, comboScale;
    int combo;
};
/// The attacker's state between frames.
struct MeleeState {
    float timer, swing, comboTimer;
    int comboStep;
    unsigned char swinging, pad[3];
};

/// MeleeAttacker::Swing's bookkeeping: the combo step, the timers, and whether the hit is timed (true: it lands
/// during Update's window; false: at once, then MeleeInstantDone).
inline bool MeleeBeginSwing(MeleeState& s, const MeleeTiming& t) {
    if (s.comboTimer > 0.0f && s.comboStep + 1 < t.combo) ++s.comboStep;
    else s.comboStep = 0;
    s.comboTimer = 0.0f;
    s.swing = 0.0f;
    s.timer = std::max(0.0f, t.recovery);
    const bool timed = t.swing > 0.0f && t.hitEnd > t.hitStart;
    s.swinging = timed;
    return timed;
}
/// After an instant swing's hits: the chain stays open for the combo window.
inline void MeleeInstantDone(MeleeState& s, const MeleeTiming& t) { s.comboTimer = t.comboWindow; }
/// The damage of a hit at the current combo step.
inline float MeleeDamage(const MeleeTiming& t, int comboStep) { return t.damage * (1.0f + comboStep * t.comboScale); }
/// MeleeAttacker::Update's timers (every frame).
inline void MeleeTimers(MeleeState& s, float dt) {
    if (s.timer > 0.0f) s.timer -= dt;
    if (s.comboTimer > 0.0f) s.comboTimer -= dt;
}
/// One frame of a timed swing: bit 1 when the hit window is open this frame (hit what is in reach), bit 2 when the
/// swing ended (the chain stays open for the combo window).
inline int MeleeAdvance(MeleeState& s, const MeleeTiming& t, float dt) {
    int r = 0;
    const float prev = s.swing;
    s.swing += dt;
    if (s.swing >= t.hitStart && prev <= t.hitEnd) r |= 1;
    if (s.swing >= t.swing) {
        s.swinging = 0;
        s.comboTimer = t.comboWindow;
        r |= 2;
    }
    return r;
}
/// MeleeAttacker::Ready.
inline bool MeleeReady(const MeleeState& s) { return s.timer <= 0.0f && !s.swinging; }

/// A direction flattened onto the ground and made unit length (straight ahead, +z, when it has no length there).
inline void Flat(float x, float z, float& ox, float& oz) {
    const float m = std::sqrt(x * x + z * z);
    if (m > 1e-5f) { ox = x / m; oz = z / m; }
    else { ox = 0.0f; oz = 1.0f; }
}

/// The reach test: a target at (tx, ty, tz) against an attacker at (px, py, pz) facing (fx, fz) (already flat).
/// Box: `width`, `height`, `depth` in front. Cone: within `range` and `cosHalf` (cos of half the arc) of facing.
inline bool MeleeInside(bool hitbox, float width, float height, float depth, float range, float cosHalf, float px,
                        float py, float pz, float fx, float fz, float tx, float ty, float tz) {
    const float rx = -fz, rz = fx;   // right
    const float dx = tx - px, dy = ty - py, dz = tz - pz;
    if (hitbox) {
        const float side = dx * rx + dz * rz;
        const float ahead = dx * fx + dz * fz;
        return std::fabs(side) <= width * 0.5f && dy >= -0.25f && dy <= height && ahead >= 0.0f && ahead <= depth;
    }
    const float dist = std::sqrt(dx * dx + dz * dz);
    if (dist > range || dist < 1e-4f) return false;
    const float dot = (dx / dist) * fx + (dz / dist) * fz;
    return dot >= cosHalf - 1e-4f;
}

// ---- Ranged Weapon ---------------------------------------------------------------------------------------------

/// The gun's state between frames.
struct GunState {
    float cooldown, reloadLeft;
    int mag, reserve, shots;
    unsigned char ready, reloading, infinite, pad;
};

/// RangedWeapon::Arm: the first time, fill the magazine and take the spare rounds (-1 = never run out).
inline void GunArm(GunState& s, int magazine, int reserve) {
    if (s.ready) return;
    s.ready = 1;
    s.mag = std::max(0, magazine);
    s.infinite = reserve < 0;
    s.reserve = s.infinite ? 0 : std::max(0, reserve);
}
/// RangedWeapon::FinishReload: refill the magazine from the spare rounds.
inline void GunFinishReload(GunState& s, int magazine) {
    s.reloading = 0;
    s.reloadLeft = 0.0f;
    if (magazine <= 0) return;
    const int need = magazine - s.mag;
    if (need <= 0) return;
    if (s.infinite) { s.mag = magazine; return; }
    const int take = std::min(need, s.reserve);
    s.mag += take;
    s.reserve -= take;
}
/// RangedWeapon::Reload after Arm: 0 nothing to do, 1 refilled at once (no reload time), 2 reloading started.
inline int GunReload(GunState& s, int magazine, float reload) {
    if (s.reloading) return 0;
    if (magazine <= 0 || s.mag >= magazine) return 0;
    if (!s.infinite && s.reserve <= 0) return 0;
    if (!(reload > 0.0f)) { GunFinishReload(s, magazine); return 1; }
    s.reloading = 1;
    s.reloadLeft = reload;
    return 2;
}
/// RangedWeapon::Fire's checks after Arm: 0 cannot fire now, 1 the magazine is empty, 2 may shoot.
inline int GunCanFire(const GunState& s, float fireRate, int magazine) {
    if (s.reloading || s.cooldown > 0.0f) return 0;
    if (!(fireRate > 0.0f)) return 0;
    if (magazine > 0 && s.mag <= 0) return 1;
    return 2;
}
/// After a shot left the gun: the cooldown, one round, the count; true when it is now empty (an auto reload).
inline bool GunShot(GunState& s, float fireRate, int magazine) {
    s.cooldown = 1.0f / fireRate;
    if (magazine > 0) --s.mag;
    ++s.shots;
    return magazine > 0 && s.mag <= 0;
}
/// RangedWeapon::Update's timers: true when a reload finished this frame (then GunFinishReload was done).
inline bool GunTick(GunState& s, float dt, int magazine) {
    if (!(dt > 0.0f)) return false;
    if (s.cooldown > 0.0f) s.cooldown = std::max(0.0f, s.cooldown - dt);
    if (s.reloading) {
        s.reloadLeft -= dt;
        if (s.reloadLeft <= 0.0f) {
            GunFinishReload(s, magazine);
            return true;
        }
    }
    return false;
}

} // namespace combatlogic
} // namespace okay
