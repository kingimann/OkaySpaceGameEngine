#pragma once
// InputActions.cpp's and Gestures.cpp's links to the rest of OkayInput (the runtime's tables, the recorder, the debug
// overlay, the asset reader), for the compares that include those files but never call these: shared by
// okayinput_actions_compare.cpp and okayinput_profiles_compare.cpp, included after the OkayInput sources. Our own code.
#include <string>
#include <vector>

namespace okay {
static ActionSet g_unusedSet;
ActionSet& InputRuntime::Actions() { return g_unusedSet; }
ActionSet* InputRuntime::ActionsIfBuilt() { return nullptr; }
void InputRuntime::RebuildActions() {}
unsigned InputRuntime::ActionsSerial() { return 0; }
void InputRuntime::ForEachSet(void (*)(ActionSet&, const void*), const void*) {}
void InputRuntime::SyncPlayer0() {}
void InputRuntime::Update(float) {}
void InputRecorder::BeginFrame(float) {}
void InputRecorder::EndFrame(float) {}
void InputDebug::Record() {}
std::vector<std::string> BindingParts(const InputBinding&) { return {}; }
}  // namespace okay
