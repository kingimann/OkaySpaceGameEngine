#pragma once

namespace okay {

class Scene;
class GameObject;

/// Per-frame UI layout, shared by the game and the editor (so the edit-time
/// preview matches play): note which modals are open, settle each UIFrame
/// against its widget's own fields,
/// fit each auto-content Scroll View's extent to its children, re-arrange flex
/// layouts, and rebuild / rebind the visible rows of every List View. Call once a
/// frame before the scene updates.
void UpdateUILayouts(Scene& scene);

/// How far (screen pixels, never negative) to move a text field whose top and bottom are `top`, `bottom` up so its bottom
/// sits `margin` above an on-screen keyboard `keyboardH` high at the bottom of a screen `screenH` high. Never so far that its
/// top goes above `margin` (a very tall field keeps its top, where the caret starts, on screen). 0 with no keyboard.
float UIKeyboardLift(float top, float bottom, float screenH, float keyboardH, float margin);

/// Keeps the focused text field above the on-screen keyboard (UpdateUILayouts runs it every frame). While a field of the
/// scene has the focus and UICanvas::KeyboardHeight() > 0: the nearest Scroll View the field is in scrolls it up; what is left
/// (no scroll view, or one at its end) moves the whole screen-space UI up (UICanvas::KeyboardPan, Android's "adjustPan").
/// When the keyboard closes or the focus leaves, the scroll view goes back to where it was and the pan to 0.
struct UIKeyboardAvoid {
    GameObject* field = nullptr;   ///< the field being kept in view
    GameObject* view = nullptr;    ///< the scroll view that was moved (null: none)
    float savedScroll = 0.0f;      ///< where that scroll view was before
    float margin = 8.0f;           ///< screen pixels kept between the field and the keyboard
    void Step(Scene& scene);
    /// Put everything back (the scroll view, the pan) and forget the field.
    void Restore();
};
UIKeyboardAvoid& UIKeyboardAvoidState();

/// Give every widget in the scene a UIFrame placing it where its anchor preset
/// does (ConvertToUIFrame). Nothing moves. Returns how many were converted.
int ConvertSceneToUIFrames(Scene& scene);

} // namespace okay
