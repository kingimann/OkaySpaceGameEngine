// Unity project import, lights: the Light part (its kind, colour, strength, range and spot angle), turned so that it
// shines the way it did in Unity.
//
// Written from: the observable layout of Unity's text files (a Light document's `m_Type`, `m_Color`, `m_Intensity`,
// `m_Range` and `m_SpotAngle`, and the numbers `m_Type` takes, checked by the tests). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include "okay/Components/Light.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"

#include <algorithm>

namespace okay::unityfiles::detail {

namespace {

// One light, made at the end of the import (see ConvertLight). Ours shine along their object's Forward (+Z) but our
// cameras look along -Z, and Pos and Rot mirror for the camera, so a light needs a half turn about Y. An object that is
// only a light is turned itself; one with a shape, children or other parts keeps its rotation and gets the light on a child.
void PlaceLight(Ctx& c, GameObject* owner, const Node& b) {
    const Quat half(0.0f, 1.0f, 0.0f, 0.0f);   // 180 degrees about Y
    GameObject* go = owner;
    const auto& parts = go->Components();
    const bool onlyLight = go->transform->ChildCount() == 0 &&
                           std::all_of(parts.begin(), parts.end(), [&](const auto& p) { return p.get() == go->transform; });
    if (!onlyLight) {
        go = c.scene->CreateGameObject(owner->name + " light");
        go->transform->SetParent(owner->transform, false);
        go->transform->localRotation = half;
    } else {
        go->transform->localRotation = (go->transform->localRotation * half).Normalized();
    }
    auto* l = AddFrom<Light>(*go, b);
    switch ((int)b["m_Type"].Num(1)) {   // 0 spot, 1 directional, 2 point, 3 rectangle, 4 disc
        case 0: l->type = Light::Type::Spot; break;
        case 2: l->type = Light::Type::Point; break;
        case 3: case 4: l->type = Light::Type::Area; break;
        default: l->type = Light::Type::Directional; break;
    }
    l->color = Col(b["m_Color"]);
    l->intensity = (float)b["m_Intensity"].Num(1);
    l->range = (float)b["m_Range"].Num(10);
    l->spotAngle = (float)b["m_SpotAngle"].Num(30);
}

}  // namespace

bool ConvertLight(Ctx& c, GameObject& go, const Document& d) {
    // Lights go in last (c.atEnd): after the scene's own changes to the object's rotation, and when it is known what
    // else the object has. The job keeps its own copy of the part: a template's documents are gone by then.
    c.atEnd.push_back([&c, owner = &go, b = d.body] { PlaceLight(c, owner, b); });
    return true;
}

}  // namespace okay::unityfiles::detail
