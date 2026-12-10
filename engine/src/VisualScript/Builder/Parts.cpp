// OkayBuilder (docs/design/okaybuilder.md 4, 7.4): the one typed table of parts an object can need, what each looks like on an
// object and how it is added. It replaces the word matching the Visual Script recipes and templates used to add parts
// (VsAddTemplateComponents now reads it); the rule loader and the resolver read its names. Adding a part is done exactly as the
// recipes always did, so nothing a recipe or template gives an object changes. Written for this project.
#include "okay/VisualScript/Builder/OkayBuilder.hpp"

#include "okay/Audio/AudioClip.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/SurvivalComponents.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Components/UIBarBind.hpp"
#include "okay/Components/UIProgressBar.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scene/GameObject.hpp"

#include <algorithm>
#include <cctype>

namespace okay::vs::builder {

namespace {

bool HasCollider(const GameObject& go, bool trigger) {
    auto& o = const_cast<GameObject&>(go);   // GetComponents is not const; nothing is changed
    for (Collider3D* c : o.GetComponents<Collider3D>()) if (c->isTrigger == trigger) return true;
    for (Collider2D* c : o.GetComponents<Collider2D>()) if (c->isTrigger == trigger) return true;
    return false;
}
template <class T> bool Has(const GameObject& go) { return const_cast<GameObject&>(go).GetComponent<T>() != nullptr; }

struct PartRow {
    const char* name;
    bool (*has)(const GameObject&);
    void (*add)(GameObject&);
};
/// The table, in the order parts are added (the order the recipes always used). A trigger is a box collider that does not block; a solid is one that does (the two cannot sit on one object).
const std::vector<PartRow>& Table() {
    static const std::vector<PartRow> rows = {
        {"Rigidbody", [](const GameObject& g) { return Has<Rigidbody3D>(g) || Has<Rigidbody2D>(g); },
         [](GameObject& g) { if (!g.GetComponent<Rigidbody3D>()) g.AddComponent<Rigidbody3D>(); }},
        {"Trigger", [](const GameObject& g) { return HasCollider(g, true); },
         [](GameObject& g) { if (!g.GetComponent<BoxCollider3D>()) g.AddComponent<BoxCollider3D>()->isTrigger = true; }},
        {"Text", [](const GameObject& g) { return Has<TextRenderer>(g); },
         [](GameObject& g) { if (!g.GetComponent<TextRenderer>()) g.AddComponent<TextRenderer>(); }},
        {"Solid", [](const GameObject& g) { return HasCollider(g, false); },
         [](GameObject& g) { if (!g.GetComponent<BoxCollider3D>()) g.AddComponent<BoxCollider3D>(); }},
        {"Bar", [](const GameObject& g) { return Has<UIProgressBar>(g) && Has<UIBarBind>(g); },
         [](GameObject& g) {
             if (!g.GetComponent<UIProgressBar>()) g.AddComponent<UIProgressBar>();
             if (!g.GetComponent<UIBarBind>()) {
                 auto* bar = g.AddComponent<UIBarBind>();
                 bar->var = "health";
                 bar->min = 0.0f;
                 bar->max = 100.0f;
             }
         }},
        {"Health", [](const GameObject& g) { return Has<HealthStat>(g); },
         [](GameObject& g) {
             if (g.GetComponent<HealthStat>()) return;
             auto* hp = g.AddComponent<HealthStat>();
             hp->playDeathAnim = false;
             hp->keepBodyOnDeath = true;   // stays in the scene when it dies, so a game-over graph can run
         }},
        {"Audio", [](const GameObject& g) { return Has<AudioSource>(g); },
         [](GameObject& g) {
             if (g.GetComponent<AudioSource>()) return;
             auto* au = g.AddComponent<AudioSource>();
             au->clip = AudioClip::Sine(523.0f, 0.18f);
         }},
        {"Particles", [](const GameObject& g) { return Has<ParticleSystem>(g); },
         [](GameObject& g) { if (!g.GetComponent<ParticleSystem>()) g.AddComponent<ParticleSystem>(); }},
    };
    return rows;
}
const PartRow* Row(const std::string& name) {
    for (const PartRow& r : Table()) if (name == r.name) return &r;
    return nullptr;
}

} // namespace

const std::vector<std::string>& PartNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const PartRow& r : Table()) v.push_back(r.name);
        return v;
    }();
    return names;
}
bool IsKnownPart(const std::string& part) { return Row(part) != nullptr; }
bool PartsClash(const std::string& a, const std::string& b) {
    return (a == "Trigger" && b == "Solid") || (a == "Solid" && b == "Trigger");
}
std::vector<std::string> PartsInText(const std::string& text) {
    std::set<std::string> words;
    std::string word;
    for (char c : text + " ") {
        if (std::isalpha((unsigned char)c)) word += (char)std::tolower((unsigned char)c);
        else { if (!word.empty()) words.insert(word); word.clear(); }
    }
    std::vector<std::string> out;
    for (const PartRow& r : Table()) {
        std::string n = r.name;
        for (char& c : n) c = (char)std::tolower((unsigned char)c);
        if (words.count(n)) out.push_back(r.name);
    }
    return out;
}
std::set<std::string> PartsOn(const GameObject& go) {
    std::set<std::string> out;
    for (const PartRow& r : Table()) if (r.has(go)) out.insert(r.name);
    return out;
}
bool AddPart(GameObject& go, const std::string& part) {
    const PartRow* r = Row(part);
    if (!r) return false;
    r->add(go);
    return true;
}

} // namespace okay::vs::builder
