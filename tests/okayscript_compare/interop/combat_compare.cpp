// The combat maths (engine/include/okay/Combat/CombatLogic.hpp: the C++ that the Health Stat, Survival Stats, the
// weapon book, the Melee Attacker and the Ranged Weapon run) against their OkayScript port
// (okayscript/engine/gameplay/combat.okay, compiled with `okayscript build --emit obj` and linked here). Every
// function runs on the same random inputs, special floats included (NaN, infinities, -0, huge and tiny values); the
// floats must be the same bits (or both a NaN: which NaN an instruction keeps is not the source's choice), the rest
// the same values. The swing and gun state machines run as random sequences of
// calls on one state per side, compared after every call. With OKAY_INTEROP_TIMING=1 it also times both sides (to
// standard error). Our own code.
#include "c_abi.hpp"
#include "okay/Combat/CombatLogic.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace cl = okay::combatlogic;

// A weapon definition's numbers in WeaponDefinition's order (combat.okay's WeaponNumbers).
struct WNum {
    float damage, range, knockback, swingTime, arc, hitStart, hitEnd;
    int combo;
    float comboWindow, comboScale, hitboxWidth, hitboxHeight, hitboxDepth, fireRate;
    int magazine, ammo;
    float reload, spread, projectileSpeed;
};

extern "C" {
OKAY_C float okay_combat_sane_damage(float a);
OKAY_C bool okay_combat_health_damage(cl::HealthHit* h);
OKAY_C bool okay_combat_survival_damage(cl::HealthHit* h);
OKAY_C float okay_combat_health_heal(float health, float maxHealth, float overhealMax, bool dead, float a);
OKAY_C bool okay_combat_resistance_value(float r, float* out);
OKAY_C void okay_combat_sanitize(WNum* w);
OKAY_C int32_t okay_combat_weapon_issues(WNum* w, bool gun);
OKAY_C bool okay_combat_melee_begin_swing(cl::MeleeState* s, cl::MeleeTiming* t);
OKAY_C void okay_combat_melee_instant_done(cl::MeleeState* s, cl::MeleeTiming* t);
OKAY_C float okay_combat_melee_damage(cl::MeleeTiming* t, int32_t comboStep);
OKAY_C void okay_combat_melee_timers(cl::MeleeState* s, float dt);
OKAY_C int32_t okay_combat_melee_advance(cl::MeleeState* s, cl::MeleeTiming* t, float dt);
OKAY_C bool okay_combat_melee_ready(cl::MeleeState* s);
OKAY_C void okay_combat_flat(float x, float z, float* out);
OKAY_C bool okay_combat_melee_inside(bool hitbox, float width, float height, float depth, float range, float cosHalf,
                                     float px, float py, float pz, float fx, float fz, float tx, float ty, float tz);
OKAY_C void okay_combat_gun_arm(cl::GunState* s, int32_t magazine, int32_t reserve);
OKAY_C void okay_combat_gun_finish_reload(cl::GunState* s, int32_t magazine);
OKAY_C int32_t okay_combat_gun_reload(cl::GunState* s, int32_t magazine, float reload);
OKAY_C int32_t okay_combat_gun_can_fire(cl::GunState* s, float fireRate, int32_t magazine);
OKAY_C bool okay_combat_gun_shot(cl::GunState* s, float fireRate, int32_t magazine);
OKAY_C bool okay_combat_gun_tick(cl::GunState* s, float dt, int32_t magazine);
}

static_assert(sizeof(cl::HealthHit) == 40, "HealthHit layout");
static_assert(sizeof(cl::MeleeState) == 20 && sizeof(cl::MeleeTiming) == 32, "melee layout");
static_assert(sizeof(cl::GunState) == 24 && sizeof(WNum) == 76, "gun and weapon layout");

namespace {

InputRandom rnd(0x6C8E9CF570932BD5ULL);
const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

// A float for game numbers: mostly ordinary values, sometimes a special one.
float F(float lo, float hi) {
    switch (rnd.Below(24)) {
    case 0: return kNaN;
    case 1: return kInf;
    case 2: return -kInf;
    case 3: return -0.0f;
    case 4: return 0.0f;
    case 5: return 1e-30f;
    case 6: return 3.0e38f;
    case 7: return -float(rnd.Below(100));
    case 8: return float(rnd.Below(5));
    default: return lo + (hi - lo) * float(rnd.Below(1000001)) / 1000000.0f;
    }
}
int I(int lo, int hi) {
    switch (rnd.Below(16)) {
    case 0: return -1;
    case 1: return 0;
    case 2: return -int(rnd.Below(1000));
    case 3: return 100000 + int(rnd.Below(2000000));
    default: return lo + int(rnd.Below(uint32_t(hi - lo + 1)));
    }
}
bool SameHit(const cl::HealthHit& a, const cl::HealthHit& b, const char* what, int i) {
    bool ok = SameFloat(a.health, b.health, what, i, true);
    ok = SameFloat(a.dealt, b.dealt, what, i, true) && ok;
    ok = SameFloat(a.sane, b.sane, what, i, true) && ok;
    if (a.took != b.took || a.killed != b.killed) {
        std::printf("  %s #%d: took/killed C++ %d/%d, OkayScript %d/%d\n", what, i, a.took, a.killed, b.took, b.killed);
        ok = false;
    }
    return ok;
}
bool SameWeapon(const WNum& a, const WNum& b, int i) {
    if (std::memcmp(&a, &b, sizeof a) == 0) return true;
    std::printf("  sanitize #%d: the numbers differ\n", i);
    return false;
}
bool SameMelee(const cl::MeleeState& a, const cl::MeleeState& b, const char* what, int i) {
    bool ok = SameFloat(a.timer, b.timer, what, i, true);
    ok = SameFloat(a.swing, b.swing, what, i, true) && ok;
    ok = SameFloat(a.comboTimer, b.comboTimer, what, i, true) && ok;
    if (a.comboStep != b.comboStep || a.swinging != b.swinging) {
        std::printf("  %s #%d: step/swinging C++ %d/%d, OkayScript %d/%d\n", what, i, a.comboStep, a.swinging, b.comboStep,
                    b.swinging);
        ok = false;
    }
    return ok;
}
bool SameGun(const cl::GunState& a, const cl::GunState& b, const char* what, int i) {
    bool ok = SameFloat(a.cooldown, b.cooldown, what, i, true);
    ok = SameFloat(a.reloadLeft, b.reloadLeft, what, i, true) && ok;
    if (a.mag != b.mag || a.reserve != b.reserve || a.shots != b.shots || a.ready != b.ready ||
        a.reloading != b.reloading || a.infinite != b.infinite) {
        std::printf("  %s #%d: C++ %d/%d/%d/%d/%d/%d, OkayScript %d/%d/%d/%d/%d/%d\n", what, i, a.mag, a.reserve, a.shots,
                    a.ready, a.reloading, a.infinite, b.mag, b.reserve, b.shots, b.ready, b.reloading, b.infinite);
        ok = false;
    }
    return ok;
}
template <class T>
bool SameValue(T a, T b, const char* what, int i) {
    if (a == b) return true;
    std::printf("  %s #%d: C++ %lld, OkayScript %lld\n", what, i, (long long)a, (long long)b);
    return false;
}

cl::HealthHit RandHit() {
    cl::HealthHit h{};
    h.health = F(-10.0f, 200.0f);
    h.armor = rnd.Below(2) ? 0.0f : F(-5.0f, 30.0f);
    h.equipArmor = rnd.Below(2) ? 0.0f : F(-5.0f, 20.0f);
    h.resistance = rnd.Below(2) ? 0.0f : F(-0.5f, 1.5f);
    h.minDamage = rnd.Below(2) ? 0.0f : F(0.0f, 10.0f);
    h.typeRes = rnd.Below(2) ? 0.0f : F(-1.0f, 1.0f);
    h.amount = F(-5.0f, 300.0f);
    h.blocked = rnd.Below(6) == 0;
    return h;
}
WNum RandWeapon() {
    WNum w;
    w.damage = F(0, 100); w.range = F(0, 50); w.knockback = F(0, 20); w.swingTime = F(0, 2); w.arc = F(-30, 400);
    w.hitStart = F(0, 1); w.hitEnd = F(0, 1); w.combo = I(-3, 30); w.comboWindow = F(0, 2); w.comboScale = F(-1, 1);
    w.hitboxWidth = F(0, 3); w.hitboxHeight = F(0, 3); w.hitboxDepth = F(0, 3); w.fireRate = F(0, 20);
    w.magazine = I(-5, 200); w.ammo = I(-5, 500); w.reload = F(0, 3); w.spread = F(0, 10); w.projectileSpeed = F(0, 80);
    return w;
}
cl::MeleeTiming RandTiming() {
    cl::MeleeTiming t{};
    t.damage = F(0, 60); t.recovery = F(-0.5f, 1.5f); t.swing = F(-0.2f, 1.0f); t.hitStart = F(0, 0.6f);
    t.hitEnd = F(0, 0.8f); t.comboWindow = F(0, 1.2f); t.comboScale = F(-0.5f, 1.0f);
    t.combo = rnd.Below(8) == 0 ? I(-2, 25) : 1 + int(rnd.Below(5));
    return t;
}
float Dt() { return rnd.Below(10) == 0 ? F(-0.1f, 0.5f) : float(1 + rnd.Below(50)) / 240.0f; }

}  // namespace

int main() {
    constexpr int kCount = 50000;
    int bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const float a = F(-100.0f, 1000.0f);
        if (!SameBits(cl::SaneDamage(a), okay_combat_sane_damage(a), "sane_damage", i)) ++bad;
    }
    ReportCount("sane_damage", kCount, bad);

    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        cl::HealthHit h = RandHit(), o = h;
        const bool survival = (i & 1) != 0;
        const bool r1 = survival ? cl::SurvivalDamage(h) : cl::HealthDamage(h);
        const bool r2 = survival ? okay_combat_survival_damage(&o) : okay_combat_health_damage(&o);
        bool ok = SameValue(r1, r2, "damage", i);
        if (!SameHit(h, o, "damage", i) || !ok) ++bad;
    }
    ReportCount("health_and_survival_damage", kCount, bad);

    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const float health = F(-10, 200), mx = F(1, 200), over = F(-10, 50), amount = F(-20, 300);
        const bool dead = rnd.Below(8) == 0;
        const float x = cl::HealthHeal(health, mx, over, dead, amount);
        const float y = okay_combat_health_heal(health, mx, over, dead, amount);
        float v1 = 7.0f, v2 = 7.0f;
        const float r = F(-3, 3);
        const bool k1 = cl::ResistanceValue(r, v1), k2 = okay_combat_resistance_value(r, &v2);
        bool ok = SameFloat(x, y, "heal", i, true);
        ok = SameValue(k1, k2, "resistance", i) && SameFloat(v1, v2, "resistance", i, true) && ok;
        if (!ok) ++bad;
    }
    ReportCount("heal_and_resistance", kCount, bad);

    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        WNum w = RandWeapon(), o = w;
        const bool gun = (i & 1) != 0;
        const int b1 = cl::WeaponIssues(w, gun), b2 = okay_combat_weapon_issues(&o, gun);
        cl::Sanitize(w);
        okay_combat_sanitize(&o);
        const int c1 = cl::WeaponIssues(w, gun), c2 = okay_combat_weapon_issues(&o, gun);
        bool ok = SameValue(b1, b2, "issues", i) && SameValue(c1, c2, "issues", i);
        if (!SameWeapon(w, o, i) || !ok) ++bad;
    }
    ReportCount("weapon_sanitize_and_issues", kCount, bad);

    // The swing: random sequences of Swing (when ready, or forced), Update and the damage of the current step.
    bad = 0;
    int calls = 0;
    for (int run = 0; run < 2000; ++run) {
        cl::MeleeState s{}, o{};
        cl::MeleeTiming t = RandTiming();
        bool runOk = true;
        for (int k = 0; k < 60; ++k, ++calls) {
            const int what = int(rnd.Below(10));
            bool ok = true;
            if (what < 2) {
                if (cl::MeleeReady(s) != okay_combat_melee_ready(&o)) ok = false;
                if (rnd.Below(3) == 0) t = RandTiming();   // the weapon changed between swings
                const bool a = cl::MeleeBeginSwing(s, t), b = okay_combat_melee_begin_swing(&o, &t);
                ok = SameValue(a, b, "swing", calls) && ok;
                if (!a) { cl::MeleeInstantDone(s, t); okay_combat_melee_instant_done(&o, &t); }
            } else {
                const float dt = Dt();
                cl::MeleeTimers(s, dt);
                okay_combat_melee_timers(&o, dt);
                if (s.swinging) {
                    const int a = cl::MeleeAdvance(s, t, dt), b = okay_combat_melee_advance(&o, &t, dt);
                    ok = SameValue(a, b, "advance", calls) && ok;
                }
            }
            ok = SameFloat(cl::MeleeDamage(t, s.comboStep), okay_combat_melee_damage(&t, o.comboStep), "melee_damage", calls, true) && ok;
            ok = SameMelee(s, o, "melee", calls) && ok;
            if (!ok) runOk = false;
        }
        if (!runOk) ++bad;
    }
    ReportCount("melee_swing_runs", 2000, bad);

    // The reach: flat facing, then box or cone; the cone's cosine as the engine computes it.
    bad = 0;
    for (int i = 0; i < kCount; ++i) {
        float fl1[2], fl2[2];
        const float vx = rnd.Below(10) == 0 ? 0.0f : F(-1, 1), vz = rnd.Below(10) == 0 ? 1e-6f : F(-1, 1);
        cl::Flat(vx, vz, fl1[0], fl1[1]);
        okay_combat_flat(vx, vz, fl2);
        bool ok = SameBits(fl1[0], fl2[0], "flat", i) && SameBits(fl1[1], fl2[1], "flat", i);
        const bool box = rnd.Below(2) != 0;
        const float w = F(0, 3), h = F(0, 3), d0 = F(0, 3), range = F(0, 5), arc = F(0, 360);
        const float cosHalf0 = std::cos(arc * 0.5f * okay::Mathf::Deg2Rad);
        const float px = F(-10, 10), py = F(-2, 2), pz = F(-10, 10);
        const float tx = px + F(-4, 4), ty = py + F(-1, 2), tz = pz + F(-4, 4);
        float cosHalf = cosHalf0, d = d0;
        if (i % 4 == 0) {   // right on the edge: the cone's cosine or the box's depth exactly where the target is
            const float dx = tx - px, dz = tz - pz, dist = std::sqrt(dx * dx + dz * dz);
            if (dist > 0.0f) {
                const float dot = (dx / dist) * fl1[0] + (dz / dist) * fl1[1];
                cosHalf = dot + 1e-4f;
            }
            d = dx * fl1[0] + dz * fl1[1];
        }
        const bool a = cl::MeleeInside(box, w, h, d, range, cosHalf, px, py, pz, fl1[0], fl1[1], tx, ty, tz);
        const bool b = okay_combat_melee_inside(box, w, h, d, range, cosHalf, px, py, pz, fl1[0], fl1[1], tx, ty, tz);
        ok = SameValue(a, b, "inside", i) && ok;
        if (!ok) ++bad;
    }
    ReportCount("melee_reach", kCount, bad);

    // The gun: random sequences of Arm, Reload, Fire (check, then the shot) and Update.
    bad = 0;
    calls = 0;
    for (int run = 0; run < 2000; ++run) {
        cl::GunState s{}, o{};
        int magazine = I(-2, 30), reserve = I(-3, 90);
        float reload = F(0, 2), fireRate = F(0, 15);
        bool runOk = true;
        for (int k = 0; k < 80; ++k, ++calls) {
            bool ok = true;
            const int what = int(rnd.Below(12));
            if (rnd.Below(40) == 0) { magazine = I(-2, 30); reload = F(0, 2); fireRate = F(0, 15); }
            if (what == 0) {
                cl::GunArm(s, magazine, reserve);
                okay_combat_gun_arm(&o, magazine, reserve);
            } else if (what < 3) {
                cl::GunArm(s, magazine, reserve);
                okay_combat_gun_arm(&o, magazine, reserve);
                ok = SameValue(cl::GunReload(s, magazine, reload), okay_combat_gun_reload(&o, magazine, reload), "reload", calls);
            } else if (what < 7) {
                cl::GunArm(s, magazine, reserve);
                okay_combat_gun_arm(&o, magazine, reserve);
                const int a = cl::GunCanFire(s, fireRate, magazine), b = okay_combat_gun_can_fire(&o, fireRate, magazine);
                ok = SameValue(a, b, "can_fire", calls);
                if (a == 2 && b == 2)
                    ok = SameValue(cl::GunShot(s, fireRate, magazine), okay_combat_gun_shot(&o, fireRate, magazine), "shot", calls) && ok;
            } else if (what == 7) {
                cl::GunFinishReload(s, magazine);
                okay_combat_gun_finish_reload(&o, magazine);
            } else {
                const float dt = Dt();
                ok = SameValue(cl::GunTick(s, dt, magazine), okay_combat_gun_tick(&o, dt, magazine), "tick", calls);
            }
            ok = SameGun(s, o, "gun", calls) && ok;
            if (!ok) runOk = false;
        }
        if (!runOk) ++bad;
    }
    ReportCount("gun_runs", 2000, bad);

    if (TimingWanted()) {
        static cl::HealthHit hits[kCount];
        for (auto& h : hits) h = RandHit();
        volatile float sink = 0;
        const double a = BestSeconds([&] {
            float acc = 0;
            for (const auto& h0 : hits) { cl::HealthHit h = h0; cl::HealthDamage(h); acc += h.dealt; }
            sink = acc;
        });
        const double b = BestSeconds([&] {
            float acc = 0;
            for (const auto& h0 : hits) { cl::HealthHit h = h0; okay_combat_health_damage(&h); acc += h.dealt; }
            sink = acc;
        });
        TimingLine("health_damage", a, b, kCount, "call");
        cl::MeleeTiming t = RandTiming();
        const double c = BestSeconds([&] {
            float acc = 0;
            for (int i = 0; i < kCount; ++i) acc += float(cl::MeleeInside(i & 1, 1.2f, 1.6f, 1.4f, 2.5f, 0.5f, 0, 0, 0, 0, 1, float(i % 7) - 3.0f, 0.5f, float(i % 5) - 1.0f));
            sink = acc;
        });
        const double d = BestSeconds([&] {
            float acc = 0;
            for (int i = 0; i < kCount; ++i) acc += float(okay_combat_melee_inside(i & 1, 1.2f, 1.6f, 1.4f, 2.5f, 0.5f, 0, 0, 0, 0, 1, float(i % 7) - 3.0f, 0.5f, float(i % 5) - 1.0f));
            sink = acc;
        });
        TimingLine("melee_inside", c, d, kCount, "call");
        (void)t;
        (void)sink;
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
