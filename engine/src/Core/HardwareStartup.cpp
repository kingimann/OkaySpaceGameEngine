// The shared start-up step for okay::hw (see the header). Our own code.
#include "okay/Core/HardwareStartup.hpp"
#include "okay/Core/DisplaySettings.hpp"
#include "okay/Core/FrameOverlay.hpp"
#include "okay/Core/Log.hpp"
#include <cstdlib>

namespace okay::hwstartup {

namespace {
hw::ResolvedProfile g_resolved;
bool g_applyOverride = false;
bool g_autoPick = false;

// What happened to the automatic pick (round H3): logged by Begin / NoteRenderer.
std::string g_applied;

void Resolve() {
    const char* env = std::getenv("OKAY_QUALITY");
    const hw::Snapshot& s = hw::Current();
    // Only the player's own saved level counts as "saved": a level marked as the automatic pick is redone every run, and a
    // level applied for this run only is not saved at all.
    g_resolved = hw::ResolveProfile(s, DisplaySettings::PlayerQuality(), env);
    DisplaySettings::SetDetectedQuality((int)g_resolved.automatic.profile);
    g_applied.clear();
    if (g_applyOverride && g_resolved.source == hw::ProfileSource::Override &&
        (!DisplaySettings::QualityForThisRun() || DisplaySettings::Quality() != (int)g_resolved.profile)) {
        DisplaySettings::SetQualityForThisRun((int)g_resolved.profile);
        g_applied = std::string("applied ") + hw::ProfileName(g_resolved.profile) + " for this run (OKAY_QUALITY), nothing saved";
    }
    if (g_applyOverride && g_autoPick && g_resolved.source == hw::ProfileSource::Auto) {
        const int pick = (int)g_resolved.automatic.profile;
        const bool software = !s.renderer.backend.empty() && !s.renderer.gpu;
        if (software) {
            // The software renderer draws on the CPU: Low for this run, and the saved automatic level is left as it is,
            // so the next run with a working GPU renderer picks again.
            if (!DisplaySettings::QualityForThisRun() || DisplaySettings::Quality() != (int)hw::Profile::Low) {
                DisplaySettings::SetQualityForThisRun((int)hw::Profile::Low);
                g_applied = "applied Low for this run because the software renderer is drawing (the saved Auto level is kept)";
            }
        } else if (!DisplaySettings::QualityChosen()) {
            DisplaySettings::SetQualityAuto(pick);
            g_applied = std::string("first run: applied the automatic pick ") + hw::ProfileName(g_resolved.automatic.profile) +
                        " and saved it as Auto (the player can change it in Settings)";
        } else if (DisplaySettings::QualityAuto() && !DisplaySettings::QualityForThisRun() && DisplaySettings::Quality() != pick) {
            const int was = DisplaySettings::Quality();
            DisplaySettings::SetQualityAuto(pick);
            g_applied = std::string("Auto: the automatic pick changed from ") + DisplaySettings::QualityName(was) + " to " +
                        hw::ProfileName(g_resolved.automatic.profile) + ", applied and saved";
        }
    }
    const hw::GpuInfo* g = s.BestGpu();
    std::string line = "profile " + ProfileText(g_resolved);
    if (g) line += " - " + g->name;
    line += ", " + std::to_string(s.cpu.logicalThreads) + " threads, " + hw::FormatBytes(s.memory.totalBytes) + " RAM";
    FrameOverlay::HardwareLine() = line;
}
} // namespace

namespace {
void LogApplied() {
    if (!g_applied.empty()) { Log::Info("[hw] quality: ", g_applied); return; }
    if (!g_applyOverride) return;
    if (g_resolved.source == hw::ProfileSource::Saved)
        Log::Info("[hw] quality: ", hw::ProfileName(g_resolved.profile), " chosen by the player in Settings - kept");
    else if (g_resolved.source == hw::ProfileSource::Auto && !g_autoPick && !DisplaySettings::QualityChosen())
        Log::Info("[hw] quality: the automatic first-run pick is off for this game (Build Settings > Graphics); the game's own "
                  "render settings apply until the player chooses a level in Settings");
    else if (g_resolved.source == hw::ProfileSource::Auto && DisplaySettings::QualityAuto())
        Log::Info("[hw] quality: Auto - ", DisplaySettings::QualityName(DisplaySettings::Quality()), " (saved as the automatic pick, unchanged)");
}
} // namespace

std::string ProfileText(const hw::ResolvedProfile& r) {
    std::string s = hw::ProfileName(r.profile);
    s += " (";
    s += hw::ProfileSourceName(r.source);
    if (r.source != hw::ProfileSource::Auto && r.automatic.profile != r.profile) {
        s += "; auto would pick ";
        s += hw::ProfileName(r.automatic.profile);
    }
    s += ")";
    return s;
}

hw::ResolvedProfile Begin(const std::vector<std::pair<std::string, std::string>>& folders, bool applyOverride, bool autoPick) {
    g_applyOverride = applyOverride;
    g_autoPick = applyOverride && autoPick;
    DisplaySettings::SetAutoQualityEnabled(g_autoPick);
    hw::DetectOptions opt;
    opt.folders = folders;
    hw::SetCurrent(hw::Detect(opt));
    const hw::Snapshot& s = hw::Current();
    Log::Info("[hw] ", hw::SummaryLine(s));
    Log::Info("[hw] instruction sets: ", hw::IsaList(s.cpu).empty() ? std::string("not detected") : hw::IsaList(s.cpu));
    for (const hw::StorageInfo& st : s.storage) {
        if (st.ok) Log::Info("[hw] ", st.label, " folder: ", hw::FormatBytes(st.freeBytes), " free of ", hw::FormatBytes(st.totalBytes), ", ", hw::DriveKindName(st.kind));
        else Log::Info("[hw] ", st.label, " folder: could not be read (", st.path, ")");
    }
    if (!s.os.restrictions.empty()) Log::Info("[hw] restrictions: ", s.os.restrictions);
    Resolve();
    if (const char* env = std::getenv("OKAY_QUALITY"); env && *env && g_resolved.source != hw::ProfileSource::Override)
        Log::Warning("[hw] OKAY_QUALITY='", env, "' is not low, medium, high or auto: ignored");
    Log::Info("[hw] quality profile: ", ProfileText(g_resolved), " - automatic pick ", hw::ProfileName(g_resolved.automatic.profile),
              " because ", g_resolved.automatic.reason);
    LogApplied();
    return g_resolved;
}

void NoteRenderer(const hw::RendererInfo& r) {
    hw::NoteRenderer(r);
    std::string v = r.backend;
    if (!r.device.empty()) v += " - " + r.device;
    if (!r.version.empty()) v += " - " + r.version;
    if (r.maxTextureSize) v += " - max texture " + std::to_string(r.maxTextureSize);
    Log::Info("[hw] renderer: ", v);
    const hw::Profile before = g_resolved.automatic.profile;
    Resolve();
    if (g_resolved.automatic.profile != before)
        Log::Info("[hw] quality profile now: ", ProfileText(g_resolved), " (", g_resolved.automatic.reason, ")");
    if (!g_applied.empty()) Log::Info("[hw] quality: ", g_applied);
}

const hw::ResolvedProfile& Resolved() { return g_resolved; }

} // namespace okay::hwstartup
