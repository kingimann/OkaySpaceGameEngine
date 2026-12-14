#include "okay/Components/MeleeAttacker.hpp"
#include "okay/Combat/WeaponDefinition.hpp"
#include "okay/Combat/CombatLogic.hpp"
#include "okay/Components/ActionList.hpp"
#include "okay/Components/NPCController.hpp"
#include "okay/Components/Stats.hpp"
#include "okay/Components/SurvivalComponents.hpp"
#include "okay/Components/SurvivalStats.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Math/Mathf.hpp"
#include <algorithm>
#include <cmath>

namespace okay {

namespace {

struct MeleeTune {
    float damage = 15.0f;
    float range = 2.5f;
    float arc = 120.0f;
    float recovery = 0.5f;
    float swing = 0.0f;
    float hitStart = 0.0f;
    float hitEnd = 0.0f;
    float knockback = 0.0f;
    int combo = 1;
    float comboWindow = 0.6f;
    float comboScale = 0.25f;
    bool hitbox = false;
    float width = 1.2f;
    float height = 1.6f;
    float depth = 1.4f;
};

// The swing's numbers, its bookkeeping and the reach test are in Combat/CombatLogic.hpp (shared with the OkayScript
// comparison test); this file keeps the scene walk and the damage calls.
Vec3 Flat(const Vec3& v) {
    float x = 0.0f, z = 0.0f;
    combatlogic::Flat(v.x, v.z, x, z);
    return Vec3{x, 0.0f, z};
}

combatlogic::MeleeTiming Timing(const MeleeTune& t) {
    combatlogic::MeleeTiming m{};
    m.damage = t.damage; m.recovery = t.recovery; m.swing = t.swing; m.hitStart = t.hitStart; m.hitEnd = t.hitEnd;
    m.comboWindow = t.comboWindow; m.comboScale = t.comboScale; m.combo = t.combo;
    return m;
}

bool CanBeHurt(const GameObject* g) {
    return g->GetComponent<HealthStat>() || g->GetComponent<SurvivalStats>() ||
           g->GetComponent<Stats>() || g->GetComponent<NPCController>();
}

const WeaponDefinition* Chosen(const MeleeAttacker& m) {
    const WeaponDefinition* w = FindWeapon(m.weapon, m.weaponFile);
    if (!w && m.weapon.empty() && m.weaponFile.empty()) w = WeaponForHolder(m.gameObject);
    if (w && w->kind != WeaponKind::Melee) return nullptr;
    return w;
}

MeleeTune TuneOf(const MeleeAttacker& m) {
    MeleeTune t;
    t.damage = m.damage;
    t.range = m.range;
    t.arc = m.arc;
    t.recovery = m.cooldown;
    t.swing = m.swingTime;
    t.hitStart = m.hitStart;
    t.hitEnd = m.hitEnd;
    t.knockback = m.knockback;
    t.combo = std::max(1, m.comboSteps);
    t.comboWindow = m.comboWindow;
    t.comboScale = m.comboBonus;
    t.hitbox = m.useHitbox;
    t.width = m.hitboxWidth;
    t.height = m.hitboxHeight;
    t.depth = m.hitboxDepth;
    if (const WeaponDefinition* w = Chosen(m)) {
        t.damage = w->damage;
        t.range = w->range;
        t.arc = w->arc;
        t.knockback = w->knockback;
        t.swing = w->swingTime;
        t.hitStart = w->hitStart;
        t.hitEnd = w->hitEnd;
        t.combo = std::max(1, w->combo);
        t.comboWindow = w->comboWindow;
        t.comboScale = w->comboScale;
        t.hitbox = w->useHitbox;
        t.width = w->hitboxWidth;
        t.height = w->hitboxHeight;
        t.depth = w->hitboxDepth;
        t.recovery = std::max(m.cooldown, w->swingTime);
    }
    return t;
}

bool Inside(const MeleeAttacker& m, const MeleeTune& t, const Vec3& target) {
    if (!m.transform) return false;
    const Vec3 pos = m.transform->Position();
    const Vec3 fwd = Flat(m.transform->Forward());
    const float cosHalf = t.hitbox ? 0.0f : std::cos(t.arc * 0.5f * Mathf::Deg2Rad);
    return combatlogic::MeleeInside(t.hitbox, t.width, t.height, t.depth, t.range, cosHalf, pos.x, pos.y, pos.z, fwd.x,
                                    fwd.z, target.x, target.y, target.z);
}

} // namespace

void MeleeAttacker::Swing() {
    if (!gameObject || !transform || m_swinging) return;
    const MeleeTune t = TuneOf(*this);
    const combatlogic::MeleeTiming tm = Timing(t);
    combatlogic::MeleeState st{m_timer, m_swing, m_comboTimer, m_comboStep, (unsigned char)(m_swinging ? 1 : 0), {}};
    const bool timed = combatlogic::MeleeBeginSwing(st, tm);
    m_timer = st.timer; m_swing = st.swing; m_comboTimer = st.comboTimer; m_comboStep = st.comboStep;
    m_swinging = st.swinging != 0;
    m_hit.clear();
    if (!timed) {
        const float amount = combatlogic::MeleeDamage(tm, m_comboStep);
        const Vec3 pos = transform->Position();
        Scene* scene = gameObject->scene();
        if (scene && amount > 0.0f) {
            for (const auto& up : scene->Objects()) {
                GameObject* g = up.get();
                if (!g || g == gameObject || !g->ActiveInHierarchy() || !g->transform) continue;
                if (g->IsSelfOrDescendantOf(gameObject) || !CanBeHurt(g)) continue;
                if (!Inside(*this, t, g->transform->Position())) continue;
                const Vec3 away = Flat(g->transform->Position() - pos);
                ApplyCombatDamage(g, amount, pos, away * t.knockback);
            }
        }
        combatlogic::MeleeInstantDone(st, tm);
        m_comboTimer = st.comboTimer;
    }
    if (Scene* scene = gameObject->scene())
        for (ActionList* al : scene->FindObjectsOfType<ActionList>()) al->ReceiveMessage("player_attack");
}

void MeleeAttacker::Update(float dt) {
    combatlogic::MeleeState st{m_timer, m_swing, m_comboTimer, m_comboStep, (unsigned char)(m_swinging ? 1 : 0), {}};
    combatlogic::MeleeTimers(st, dt);
    m_timer = st.timer; m_comboTimer = st.comboTimer;
    if (m_swinging && transform && gameObject) {
        const MeleeTune t = TuneOf(*this);
        const combatlogic::MeleeTiming tm = Timing(t);
        const int step = combatlogic::MeleeAdvance(st, tm, dt);
        m_swing = st.swing;   // the end of the swing is written after the hits, as before
        if (step & 1) {
            const float amount = combatlogic::MeleeDamage(tm, m_comboStep);
            const Vec3 pos = transform->Position();
            if (Scene* scene = gameObject->scene(); scene && amount > 0.0f) {
                for (const auto& up : scene->Objects()) {
                    GameObject* g = up.get();
                    if (!g || g == gameObject || !g->ActiveInHierarchy() || !g->transform) continue;
                    if (g->IsSelfOrDescendantOf(gameObject) || !CanBeHurt(g)) continue;
                    if (std::find(m_hit.begin(), m_hit.end(), g) != m_hit.end()) continue;
                    if (!Inside(*this, t, g->transform->Position())) continue;
                    m_hit.push_back(g);
                    const Vec3 away = Flat(g->transform->Position() - pos);
                    ApplyCombatDamage(g, amount, pos, away * t.knockback);
                }
            }
        }
        if (step & 2) {
            m_swinging = false;
            m_comboTimer = st.comboTimer;
        }
    }
    if (!IsLocallyControlled(gameObject)) return;
    if (GameInputBlocked(gameObject ? gameObject->scene() : nullptr)) return;
    const bool pressed = (attackKey && Input::GetKeyDown(attackKey)) ||
                         (useMouse && InputActions::ControlMouseDown("Fire", 0));   // the "Fire" action once rebound
    if (pressed && Ready()) Swing();
}

} // namespace okay
