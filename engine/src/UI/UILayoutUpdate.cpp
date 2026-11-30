#include "okay/UI/UILayoutUpdate.hpp"
#include "okay/Components/UIElement.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Math/Mathf.hpp"
#include <vector>

namespace okay {

void UpdateUILayouts(Scene& scene) {
    // List views create their pooled rows (new scene objects), so collect them
    // before laying any out.
    UIModal::RefreshOpenOrder();   // which modals are shown, newest on top
    static thread_local std::vector<UIListView*> lists;
    lists.clear();
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        // Settle every UIFrame against its widget's fields first, so writes made
        // during the coming update (a script's Start, say) are picked up as changes.
        if (go->GetComponent<UIFrame>()) GetUIRect(go);
        if (auto* lg = go->GetComponent<UILayoutGroup>())
            if (lg->IsFlex()) lg->Arrange();
        if (auto* sv = go->GetComponent<UIScrollView>())
            if (sv->autoContent) {
                const float ch = ScrollViewContentHeight(go), cw = ScrollViewContentWidth(go);
                sv->contentHeight = ch > sv->size.y ? ch : sv->size.y;
                sv->contentWidth = cw > sv->size.x ? cw : sv->size.x;
            }
        if (auto* lv = go->GetComponent<UIListView>()) lists.push_back(lv);
    }
    for (UIListView* lv : lists) lv->Layout();
    UIVisibleIf::TickHidden(scene);   // an object a condition switched off cannot update itself; bring it back when the condition holds
    UIKeyboardAvoidState().Step(scene);   // the focused text field stays above the on-screen keyboard
}

// ---- The focused field above the on-screen keyboard --------------------------------------------------------------------------
// Written for this engine from the platforms' documented behaviour (Android's windowSoftInputMode "adjustPan": the window moves
// up just enough to show the focused view; iOS apps scroll the field's scroll view by the keyboard's height).

float UIKeyboardLift(float top, float bottom, float screenH, float keyboardH, float margin) {
    if (!(keyboardH > 0.0f) || !(screenH > 0.0f)) return 0.0f;
    const float visibleBottom = screenH - keyboardH - margin;
    float lift = bottom - visibleBottom;
    const float maxLift = top - margin;           // keep the top on screen
    if (lift > maxLift) lift = maxLift;
    return lift > 0.0f ? lift : 0.0f;
}

UIKeyboardAvoid& UIKeyboardAvoidState() { static UIKeyboardAvoid s; return s; }

void UIKeyboardAvoid::Restore() {
    if (view)
        if (auto* sv = view->GetComponent<UIScrollView>()) sv->scroll = Mathf::Clamp(savedScroll, 0.0f, sv->ScrollMax());
    view = nullptr;
    field = nullptr;
    UICanvas::KeyboardPan() = 0.0f;
}

void UIKeyboardAvoid::Step(Scene& scene) {
    GameObject* focused = nullptr;
    for (const auto& up : scene.Objects()) {
        GameObject* go = up.get();
        if (!go->ActiveInHierarchy()) continue;
        if (auto* in = go->GetComponent<UIInputField>(); in && in->enabled && in->focused) { focused = go; break; }
    }
    const float W = UICanvas::Width(), H = UICanvas::Height(), K = UICanvas::KeyboardHeight();
    if (!focused || !(K > 0.0f) || !(H > 0.0f)) {
        if (field || view || UICanvas::KeyboardPan() != 0.0f) Restore();
        return;
    }
    if (focused != field) {   // another field: start from the layout as the game made it
        Restore();
        field = focused;
    }
    Vec2 o, sz;
    if (!GetUIScreenRect(field, W, H, o, sz)) return;
    float need = UIKeyboardLift(o.y, o.y + sz.y, H, K, margin);
    if (need <= 0.5f) return;
    // First the nearest Scroll View the field is in.
    for (Transform* t = field->transform ? field->transform->Parent() : nullptr; t && need > 0.5f; t = t->Parent()) {
        GameObject* g = t->gameObject;
        auto* sv = g ? g->GetComponent<UIScrollView>() : nullptr;
        if (!sv || !sv->ScrollsY()) continue;
        const float s = UIScaleFor(g, W, H) > 1e-4f ? UIScaleFor(g, W, H) : 1.0f;
        if (!view) { view = g; savedScroll = sv->scroll; }
        else if (view != g) break;   // only one scroll view is moved (and put back)
        const float before = sv->scroll;
        sv->ScrollBy(need / s);
        need -= (sv->scroll - before) * s;
        break;
    }
    // Then the whole screen-space UI, for what is left (never more than the keyboard's height).
    if (need > 0.5f) {
        float pan = UICanvas::KeyboardPan() + need / H;
        if (pan > K / H) pan = K / H;
        UICanvas::KeyboardPan() = pan;
    }
}

int ConvertSceneToUIFrames(Scene& scene) {
    int n = 0;
    for (const auto& up : scene.Objects())
        if (!up->GetComponent<UIFrame>() && ConvertToUIFrame(up.get())) ++n;
    return n;
}

} // namespace okay
