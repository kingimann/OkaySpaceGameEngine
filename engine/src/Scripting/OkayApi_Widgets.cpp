// The OkayEngine script API's UI widget functions (docs/scripting/okay_api.md, scripts/okay_api.json): sliders,
// toggles, dropdowns, tabs, the app widgets, the HUD pieces, toasts, modals and damage numbers. Written for this engine
// from the widgets' own headers (okay/Components/UI*.hpp, Crosshair.hpp); each body is one call of the widget.
#include "OkayApiInternal.hpp"
#include "okay/Components/Crosshair.hpp"
#include "okay/Components/UIAccordion.hpp"
#include "okay/Components/UIBottomSheet.hpp"
#include "okay/Components/UIBreadcrumbs.hpp"
#include "okay/Components/UIDamageNumbers.hpp"
#include "okay/Components/UIDateTimePicker.hpp"
#include "okay/Components/UIDialogueBox.hpp"
#include "okay/Components/UIDropdown.hpp"
#include "okay/Components/UIInputField.hpp"
#include "okay/Components/UIModal.hpp"
#include "okay/Components/UIPagination.hpp"
#include "okay/Components/UIRadialProgress.hpp"
#include "okay/Components/UIScrollView.hpp"
#include "okay/Components/UISearchBar.hpp"
#include "okay/Components/UISkeleton.hpp"
#include "okay/Components/UISlider.hpp"
#include "okay/Components/UITabs.hpp"
#include "okay/Components/UIToast.hpp"
#include "okay/Components/UIToggle.hpp"
#include "okay/Components/UITooltip.hpp"
#include "okay/Core/SafeCast.hpp"

namespace okay::okayapi {

namespace {
// The widget an argument names (the script's own object when it is left out), or the call is reported.
template <class C> C& Widget(GameObject* self, const V& v, const char* typeName) {
    return Need<C>(NeedObject(self, v, self, "widget"), typeName);
}
// The scene's first widget of a type (toasts, modals, damage numbers, the dialogue box sit once in a scene).
template <class C> C& First(GameObject* self, const char* typeName) {
    if (C* c = NeedScene(self).FindObjectOfType<C>()) return *c;
    throw ScriptApiError(std::string("the scene has no ") + typeName + " (add one in the Inspector)");
}
} // namespace

V UISliderValue(GameObject* self, Args& a) {
    UISlider& w = Widget<UISlider>(self, a[0], "UISlider");
    return V(w.value);
}
V UISetSlider(GameObject* self, Args& a) {
    UISlider& w = Widget<UISlider>(self, a[1], "UISlider");
    return (w.value = a[0].AsFloat(), V());
}
V UIToggleValue(GameObject* self, Args& a) {
    UIToggle& w = Widget<UIToggle>(self, a[0], "UIToggle");
    return V(w.on);
}
V UISetToggle(GameObject* self, Args& a) {
    UIToggle& w = Widget<UIToggle>(self, a[1], "UIToggle");
    return (w.on = a[0].AsBool(), V());
}
V UIDropdownValue(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[0], "UIDropdown");
    return V((float)w.value);
}
V UIDropdownText(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[0], "UIDropdown");
    return V(w.Selected());
}
V UISetDropdown(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[1], "UIDropdown");
    return (w.SetValue(SafeInt(a[0].AsFloat())), V());
}
V UISetDropdownSearch(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[1], "UIDropdown");
    return (w.SetSearchable(a[0].AsBool()), V());
}
V UISetDropdownMax(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[1], "UIDropdown");
    return (w.SetMaxVisible(SafeInt(a[0].AsFloat())), V());
}
V UISetDropdownIcon(GameObject* self, Args& a) {
    UIDropdown& w = Widget<UIDropdown>(self, a[2], "UIDropdown");
    return (w.SetOptionIcon(SafeInt(a[0].AsFloat()), a[1].AsString()), V());
}
V UITab(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[0], "UITabs");
    return V((float)w.value);
}
V UITabText(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[0], "UITabs");
    return V(w.SelectedLabel());
}
V UISelectTab(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[1], "UITabs");
    return (w.Select(SafeInt(a[0].AsFloat())), V());
}
V UISetTabBadge(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[2], "UITabs");
    return (w.SetBadge(SafeInt(a[0].AsFloat()), SafeInt(a[1].AsFloat())), V());
}
V UISetTabEnabled(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[2], "UITabs");
    return (w.SetTabEnabled(SafeInt(a[0].AsFloat()), a[1].AsBool()), V());
}
V UISetTabsClosable(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[1], "UITabs");
    return (w.SetClosable(a[0].AsBool()), V());
}
V UICloseTab(GameObject* self, Args& a) {
    UITabs& w = Widget<UITabs>(self, a[1], "UITabs");
    return (w.CloseTab(SafeInt(a[0].AsFloat())), V());
}
V UISearchText(GameObject* self, Args& a) {
    UISearchBar& w = Widget<UISearchBar>(self, a[0], "UISearchBar");
    return V(w.query);
}
V UISetSearchText(GameObject* self, Args& a) {
    UISearchBar& w = Widget<UISearchBar>(self, a[1], "UISearchBar");
    return (w.SetQuery(a[0].AsString()), V());
}
V UISearchMatches(GameObject* self, Args& a) {
    UISearchBar& w = Widget<UISearchBar>(self, a[0], "UISearchBar");
    return V((float)w.MatchCount());
}
V UISetDate(GameObject* self, Args& a) {
    UIDateTimePicker& w = Widget<UIDateTimePicker>(self, a[3], "UIDateTimePicker");
    return (w.SetDate(SafeInt(a[0].AsFloat()), SafeInt(a[1].AsFloat()), SafeInt(a[2].AsFloat())), V());
}
V UISetTime(GameObject* self, Args& a) {
    UIDateTimePicker& w = Widget<UIDateTimePicker>(self, a[2], "UIDateTimePicker");
    return (w.SetTime(SafeInt(a[0].AsFloat()), SafeInt(a[1].AsFloat())), V());
}
V UIDateText(GameObject* self, Args& a) {
    UIDateTimePicker& w = Widget<UIDateTimePicker>(self, a[0], "UIDateTimePicker");
    return V(w.Text());
}
V UIToggleSection(GameObject* self, Args& a) {
    UIAccordion& w = Widget<UIAccordion>(self, a[1], "UIAccordion");
    return (w.Toggle(SafeInt(a[0].AsFloat())), V());
}
V UISectionOpen(GameObject* self, Args& a) {
    UIAccordion& w = Widget<UIAccordion>(self, a[1], "UIAccordion");
    return V(w.IsExpanded(SafeInt(a[0].AsFloat())));
}
V UISelectCrumb(GameObject* self, Args& a) {
    UIBreadcrumbs& w = Widget<UIBreadcrumbs>(self, a[1], "UIBreadcrumbs");
    return (w.Select(SafeInt(a[0].AsFloat())), V());
}
V UICrumbPath(GameObject* self, Args& a) {
    UIBreadcrumbs& w = Widget<UIBreadcrumbs>(self, a[0], "UIBreadcrumbs");
    return V(w.Path());
}
V UIPage(GameObject* self, Args& a) {
    UIPagination& w = Widget<UIPagination>(self, a[0], "UIPagination");
    return V((float)w.Page());
}
V UIPageCount(GameObject* self, Args& a) {
    UIPagination& w = Widget<UIPagination>(self, a[0], "UIPagination");
    return V((float)w.PageCount());
}
V UISetPage(GameObject* self, Args& a) {
    UIPagination& w = Widget<UIPagination>(self, a[1], "UIPagination");
    return (w.SetPage(SafeInt(a[0].AsFloat())), V());
}
V UISetLoading(GameObject* self, Args& a) {
    UISkeleton& w = Widget<UISkeleton>(self, a[1], "UISkeleton");
    return (w.SetLoading(a[0].AsBool()), V());
}
V UIOpenSheet(GameObject* self, Args& a) {
    UIBottomSheet& w = Widget<UIBottomSheet>(self, a[0], "UIBottomSheet");
    return (w.Open(), V());
}
V UICloseSheet(GameObject* self, Args& a) {
    UIBottomSheet& w = Widget<UIBottomSheet>(self, a[0], "UIBottomSheet");
    return (w.Close(), V());
}
V UISheetIsOpen(GameObject* self, Args& a) {
    UIBottomSheet& w = Widget<UIBottomSheet>(self, a[0], "UIBottomSheet");
    return V(w.IsOpen());
}
V UIKickSpread(GameObject* self, Args& a) {
    Crosshair& w = Widget<Crosshair>(self, a[1], "Crosshair");
    return (w.KickSpread(a[0].AsFloat()), V());
}
V UISetSpread(GameObject* self, Args& a) {
    Crosshair& w = Widget<Crosshair>(self, a[1], "Crosshair");
    return (w.SetSpread(a[0].AsFloat()), V());
}
V UISetSpreadRecover(GameObject* self, Args& a) {
    Crosshair& w = Widget<Crosshair>(self, a[1], "Crosshair");
    return (w.SetSpreadRecover(a[0].AsFloat()), V());
}
V UISetRadial(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetValue(a[0].AsFloat()), V());
}
V UISetRadialThickness(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetThickness(a[0].AsFloat()), V());
}
V UISetRadialStart(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetStartAngle(a[0].AsFloat()), V());
}
V UISetRadialSpin(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetSpin(a[0].AsBool()), V());
}
V UISetRadialClockwise(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetClockwise(a[0].AsBool()), V());
}
V UISetRadialPercent(GameObject* self, Args& a) {
    UIRadialProgress& w = Widget<UIRadialProgress>(self, a[1], "UIRadialProgress");
    return (w.SetShowPercent(a[0].AsBool()), V());
}
V UISetScrollInertia(GameObject* self, Args& a) {
    UIScrollView& w = Widget<UIScrollView>(self, a[1], "UIScrollView");
    return (w.SetInertia(a[0].AsFloat()), V());
}
V UISetScrollElastic(GameObject* self, Args& a) {
    UIScrollView& w = Widget<UIScrollView>(self, a[1], "UIScrollView");
    return (w.SetElastic(a[0].AsBool()), V());
}
V UISetScrollBar(GameObject* self, Args& a) {
    UIScrollView& w = Widget<UIScrollView>(self, a[1], "UIScrollView");
    return (w.SetBarStyle(SafeInt(a[0].AsFloat())), V());
}
V UISetTooltipRich(GameObject* self, Args& a) {
    UITooltip& w = Widget<UITooltip>(self, a[1], "UITooltip");
    return (w.SetRichText(a[0].AsBool()), V());
}
V UISetTooltipOffset(GameObject* self, Args& a) {
    UITooltip& w = Widget<UITooltip>(self, a[2], "UITooltip");
    return (w.SetOffset(a[0].AsFloat(), a[1].AsFloat()), V());
}
V UISetTooltipDelay(GameObject* self, Args& a) {
    UITooltip& w = Widget<UITooltip>(self, a[1], "UITooltip");
    return (w.SetDelay(a[0].AsFloat()), V());
}
V UISetInputMultiline(GameObject* self, Args& a) {
    UIInputField& w = Widget<UIInputField>(self, a[1], "UIInputField");
    return (w.SetMultiline(a[0].AsBool()), V());
}
V UISetInputLimit(GameObject* self, Args& a) {
    UIInputField& w = Widget<UIInputField>(self, a[1], "UIInputField");
    return (w.SetMaxLength(SafeInt(a[0].AsFloat())), V());
}
V UISetInputType(GameObject* self, Args& a) {
    UIInputField& w = Widget<UIInputField>(self, a[1], "UIInputField");
    return (w.SetContentType(SafeInt(a[0].AsFloat())), V());
}
V UIShowToast(GameObject* self, Args& a) {
    (void)a;
    UIToast& w = First<UIToast>(self, "UIToast");
    return (w.Push(a[0].AsString(), a[1].AsString(), SafeInt(a[2].AsFloat())), V());
}
V UISetToastDuration(GameObject* self, Args& a) {
    (void)a;
    UIToast& w = First<UIToast>(self, "UIToast");
    return (w.SetDuration(a[0].AsFloat()), V());
}
V UISetToastCorner(GameObject* self, Args& a) {
    (void)a;
    UIToast& w = First<UIToast>(self, "UIToast");
    return (w.SetCorner(SafeInt(a[0].AsFloat())), V());
}
V UISetToastMax(GameObject* self, Args& a) {
    (void)a;
    UIToast& w = First<UIToast>(self, "UIToast");
    return (w.SetMaxStack(SafeInt(a[0].AsFloat())), V());
}
V UIToastCount(GameObject* self, Args& a) {
    (void)a;
    UIToast& w = First<UIToast>(self, "UIToast");
    return V((float)w.Count());
}
V UIOpenModal(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.Open(), V());
}
V UICloseModal(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.Close(), V());
}
V UISetModalCard(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.SetStyleCard(a[0].AsBool()), V());
}
V UISetModalTitle(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.SetTitle(a[0].AsString()), V());
}
V UISetModalMessage(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.SetMessage(a[0].AsString()), V());
}
V UISetModalConfirm(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.SetConfirmText(a[0].AsString()), V());
}
V UISetModalCancel(GameObject* self, Args& a) {
    (void)a;
    UIModal& w = First<UIModal>(self, "UIModal");
    return (w.SetCancelText(a[0].AsString()), V());
}
V UIDialogueOpen(GameObject* self, Args& a) {
    (void)a;
    UIDialogueBox& w = First<UIDialogueBox>(self, "UIDialogueBox");
    return V(w.IsOpen());
}
V UIDamageNumber(GameObject* self, Args& a) {
    (void)a;
    UIDamageNumbers& w = First<UIDamageNumbers>(self, "UIDamageNumbers");
    return (w.Spawn(a[0].AsString(), a[3].AsString().empty() ? UIDamageNumbers::Kind::Normal : UIDamageNumbers::KindFromName(a[3].AsString()), Vec2{a[1].AsFloat(), a[2].AsFloat()}), V());
}

} // namespace okay::okayapi
