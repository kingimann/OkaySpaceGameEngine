#pragma once
// The start-up step the player and the editor share for okay::hw (docs/engine/hardware_detection.md): detect the
// machine once (with the folders the program cares about), keep it as hw::Current(), write what was found and which
// quality profile applies to the log, and show it in the F3 overlay. Nothing leaves the machine.
//
//   okay::hwstartup::Begin({{"game", baseDir}, {"saves", saveDir}}, true);   // after DisplaySettings::Restore()
//   ... a renderer starts ...
//   okay::hwstartup::NoteRenderer(okay::rhi::ToHardwareInfo(caps));
#include "okay/Platform/Hardware.hpp"
#include <string>
#include <utility>
#include <vector>

namespace okay::hwstartup {

/// Detect, keep and log. Then pick the profile: OKAY_QUALITY for this run (low / medium / high / auto), else the
/// player's saved quality, else the automatic pick. `applyOverride` (the player): an OKAY_QUALITY value is applied for
/// this run with DisplaySettings::SetQualityForThisRun (not saved). The automatic pick is shown (Settings marks it
/// "(recommended)", F3 shows it) but never applied on its own: a game keeps its own render settings until the player
/// chooses (round H3 of the plan, waiting for the owner). Returns what is in effect.
hw::ResolvedProfile Begin(const std::vector<std::pair<std::string, std::string>>& folders, bool applyOverride);

/// The renderer that started (or the software fallback): kept in hw::Current(), logged, and the pick redone (the
/// software renderer moves the automatic pick to Low).
void NoteRenderer(const hw::RendererInfo& r);

/// The profile resolved by the last Begin / NoteRenderer (Medium, source Auto, before Begin).
const hw::ResolvedProfile& Resolved();

/// "High (auto)", "Low (OKAY_QUALITY)", "Medium (saved; auto would pick High)": for the overlay and the editor.
std::string ProfileText(const hw::ResolvedProfile& r);

} // namespace okay::hwstartup
