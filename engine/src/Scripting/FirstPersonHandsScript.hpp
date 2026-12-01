#pragma once
// FirstPersonHands from scripts: its fields by name (the hands' look, both sides' rightPosition / leftSleeve ..., the
// view for other players) and its two reset calls. The property registry does not list this component (its Inspector is
// its own), so OkayScript's component references and the binding layer's handles (Okay.Objects.component) read and
// write it through these. Our own code.
#include "okay/Components/FirstPersonHands.hpp"
#include "okay/Core/SafeCast.hpp"
#include "okay/VisualScript/VsValue.hpp"
#include <string>

namespace okay {

inline FirstPersonHands::HandSide* FpSide(FirstPersonHands* h, const std::string& p, std::string& rest) {
    if (!h) return nullptr;
    if (p.rfind("right", 0) == 0) { rest = p.substr(5); return &h->right; }
    if (p.rfind("left", 0) == 0) { rest = p.substr(4); return &h->left; }
    return nullptr;
}
inline vs::VsValue FpHandsGet(FirstPersonHands* h, const std::string& p) {
    if (!h) return vs::VsValue{};
    if (p == "showWhenEmpty") return vs::VsValue{h->showWhenEmpty};
    if (p == "showWhileRunning") return vs::VsValue{h->showWhileRunning};
    if (p == "bobAmount") return vs::VsValue{h->bobAmount};
    if (p == "swayAmount") return vs::VsValue{h->swayAmount};
    if (p == "punchAmount") return vs::VsValue{h->punchAmount};
    if (p == "handFov") return vs::VsValue{h->handFov};
    if (p == "itemScale") return vs::VsValue{h->itemScale};
    if (p == "holdMode") return vs::VsValue{(float)h->holdMode};
    if (p == "itemOffset") return vs::VsValue{h->itemOffset};
    if (p == "itemRotation") return vs::VsValue{h->itemRotation};
    if (p == "othersItemOffset") return vs::VsValue{h->othersItemOffset};
    if (p == "othersItemRotation") return vs::VsValue{h->othersItemRotation};
    if (p == "othersArmLift") return vs::VsValue{h->othersArmLift};
    if (p == "othersArmForward") return vs::VsValue{h->othersArmForward};
    std::string rest;
    if (FirstPersonHands::HandSide* s = FpSide(h, p, rest)) {
        if (rest == "Enabled") return vs::VsValue{s->enabled};
        if (rest == "Position") return vs::VsValue{s->position};
        if (rest == "Rotation") return vs::VsValue{s->rotation};
        if (rest == "UniformScale") return vs::VsValue{s->uniformScale};
        if (rest == "Scale") return vs::VsValue{s->scale};
        if (rest == "Size") return vs::VsValue{s->size};
        if (rest == "UseColour" || rest == "UseColor") return vs::VsValue{s->useColour};
        if (rest == "Colour" || rest == "Color") return vs::VsValue{Vec3{s->colour.r, s->colour.g, s->colour.b}};
        if (rest == "Sleeve") return vs::VsValue{s->sleeve};
        if (rest == "SleeveLength") return vs::VsValue{s->sleeveLength};
        if (rest == "SleeveColour" || rest == "SleeveColor")
            return vs::VsValue{Vec3{s->sleeveColour.r, s->sleeveColour.g, s->sleeveColour.b}};
    }
    return vs::VsValue{};
}
inline bool FpHandsSet(FirstPersonHands* h, const std::string& p, const vs::VsValue& v) {
    if (!h) return false;
    auto col = [&](Color& c) {
        if (!v.IsVec3()) return;
        Vec3 q = v.AsVec3();
        c = Color{q.x, q.y, q.z, 1.0f};
    };
    if (p == "showWhenEmpty") { h->showWhenEmpty = v.AsBool(); return true; }
    if (p == "showWhileRunning") { h->showWhileRunning = v.AsBool(); return true; }
    if (p == "bobAmount") { h->bobAmount = v.AsFloat(); return true; }
    if (p == "swayAmount") { h->swayAmount = v.AsFloat(); return true; }
    if (p == "punchAmount") { h->punchAmount = v.AsFloat(); return true; }
    if (p == "handFov") { h->handFov = v.AsFloat(); return true; }
    if (p == "itemScale") { h->itemScale = v.AsFloat(); return true; }
    if (p == "holdMode") {
        int m = SafeInt(v.AsFloat());
        h->holdMode = m == 1 ? FirstPersonHands::HoldMode::Left
                    : m == 2 ? FirstPersonHands::HoldMode::Two
                             : FirstPersonHands::HoldMode::Right;
        return true;
    }
    if (p == "itemOffset" && v.IsVec3()) { h->itemOffset = v.AsVec3(); return true; }
    if (p == "itemRotation" && v.IsVec3()) { h->itemRotation = v.AsVec3(); return true; }
    if (p == "othersItemOffset" && v.IsVec3()) { h->othersItemOffset = v.AsVec3(); return true; }
    if (p == "othersItemRotation" && v.IsVec3()) { h->othersItemRotation = v.AsVec3(); return true; }
    if (p == "othersArmLift") { h->othersArmLift = v.AsFloat(); return true; }
    if (p == "othersArmForward") { h->othersArmForward = v.AsFloat(); return true; }
    std::string rest;
    if (FirstPersonHands::HandSide* s = FpSide(h, p, rest)) {
        if (rest == "Enabled") { s->enabled = v.AsBool(); return true; }
        if (rest == "Position" && v.IsVec3()) { s->position = v.AsVec3(); return true; }
        if (rest == "Rotation" && v.IsVec3()) { s->rotation = v.AsVec3(); return true; }
        if (rest == "UniformScale") { s->uniformScale = v.AsFloat(); return true; }
        if (rest == "Scale" && v.IsVec3()) { s->scale = v.AsVec3(); return true; }
        if (rest == "Size" && v.IsVec3()) { s->size = v.AsVec3(); return true; }
        if (rest == "UseColour" || rest == "UseColor") { s->useColour = v.AsBool(); return true; }
        if (rest == "Colour" || rest == "Color") { col(s->colour); return true; }
        if (rest == "Sleeve") { s->sleeve = v.AsBool(); return true; }
        if (rest == "SleeveLength") { s->sleeveLength = v.AsFloat(); return true; }
        if (rest == "SleeveColour" || rest == "SleeveColor") { col(s->sleeveColour); return true; }
    }
    return false;
}
inline bool FpHandsCall(FirstPersonHands* h, const std::string& m) {
    if (!h) return false;
    if (m == "ResetPlayerView") { h->ResetPlayerView(); return true; }
    if (m == "ResetOthersView") { h->ResetOthersView(); return true; }
    return false;
}

} // namespace okay
