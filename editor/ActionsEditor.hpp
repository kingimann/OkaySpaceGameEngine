#pragma once
// The Actions editors and the Inspector widgets around them (ActionsEditor.cpp). Moved out of main.cpp unchanged
// (docs/engine/modularization_plan.md Part B, move 9).
#include "EditorState.hpp"
#include "ActionsTable.hpp"        // ActionOpInfo
#include "imgui.h"
#include "okay/Components/ActionList.hpp"
#include "okay/UI/UIShape.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include <initializer_list>
#include <string>
#include <vector>

namespace okay { class Scene; class GameObject; class Component; class MeshRenderer; class TweenAnimation; class PlayerController;
                 struct IKJointLimit; struct StanceControl; struct ParticleGradient; struct ParticleCurve; }

namespace oked {

// The per-Action editor (op dropdown + friendly args) the Inspector and the flow graph share. Returns 0 none,
// 1 remove, 2 up, 3 down.
int DrawActionItem(okay::ActionList::Item& it, const ActionOpInfo* ops, int nops,
                          int id, bool& dirty, okay::Scene* scene = nullptr);
bool ActionOpUsesVar(const std::string& o);   // the op reads or writes a variable
const std::vector<std::string>& CollectProjectPrefabs();
bool ObjNamePicker(const char* id, std::string& value, okay::Scene* scene, bool prefab);
void TexFieldThumb(const std::string& path);
// Humanoid bones and IK helpers.
okay::GameObject* FindBone(okay::editor::EditorState& ed, okay::GameObject* root,
                            std::initializer_list<const char*> keys, int side,
                            std::initializer_list<const char*> exclude = {});
okay::Vec3 IKBonePos(okay::editor::EditorState& ed, okay::GameObject* root, const std::string& name, const okay::Vec3& fallback);
std::string MakeIKHelper(okay::editor::EditorState& ed, okay::GameObject* owner,
                                const std::string& suffix, const okay::Vec3& pos);
bool IKJointLimitUI(const char* label, okay::IKJointLimit& l);
bool DrawCustomShaderFields(okay::MeshRenderer& mr);
bool AcceptAssetPathField(std::string& field);
// Rows that wrap in a narrow panel.
bool SameLineOrWrap(float nextW);
float ButtonW(const char* label);
// Ease pickers and the Tween Animation preview.
bool EaseCombo(const char* label, int& ease, const std::string* curveText = nullptr);
bool EaseCurveField(const char* label, std::string& stored);
bool TweenPreviewActive(const okay::TweenAnimation* ta);
void StopTweenPreview();
void StartTweenPreview(okay::editor::EditorState& ed, okay::TweenAnimation* ta);
void TickTweenPreview(okay::editor::EditorState& ed, float dt);
bool ParticleGradientEditor(okay::editor::EditorState& ed, const char* id, okay::ParticleGradient& g);
bool ParticleCurveEditor(okay::editor::EditorState& ed, const char* id, okay::ParticleCurve& c);
// Component headers and the Inspector state they share with DrawInspector.
extern int sCompForceRequest;
extern int sCompForceOpen;
extern okay::Component* sMoveComp;
extern int sMoveDelta;
extern const char* sCompHeaderTip;
extern float g_inspSectionGap;
void PushCalmHeaderColors();
void PopCalmHeaderColors();
bool CompHeader(const char* label, okay::Component* comp, okay::Component** toRemove,
                       bool removable = true);
static constexpr bool kOldControllerPanels = false;
extern bool sPlayerControllerOpen;
extern okay::PlayerController* sPendingViewModeCtrl;
extern int sPendingViewMode;
bool PlayerPartHeader(okay::GameObject* go, const char* label, okay::Component* part, okay::Component** toRemove,
                             bool* owned);
void WalkSpeedHintLine(float walkSpeed);
bool NaturalSpeedsButton(const char* id);
// Script settings: the variables a script shows in Object Settings, with their setting line (group, label, tip, unit, range).
struct ScriptField {
    std::string name, type, def;
    std::string header, tooltip;          // the setting line's group= and tip=
    std::string label, unit;              // label= (shown instead of the name) and unit= (shown after the value)
    bool  hasRange = false; float rmin = 0, rmax = 1;   // range=a..b
};
std::vector<ScriptField> ParseScriptFields(const std::string& src);
ScriptField ScriptFieldFrom(const std::string& name, const std::string& type, const std::string& def,
                            const okay::ScriptSettingInfo& info);
bool KeyBindCombo(const char* label, char& key);
bool StanceControlFields(okay::StanceControl& sc, const char* id);
bool ShapeCombo(const char* label, okay::UIShape& shape, okay::editor::EditorState& ed,
                       float* radius = nullptr, float defRadius = 12.0f);
std::vector<std::string> ScriptPublicFunctions(okay::GameObject* go);

} // namespace oked
