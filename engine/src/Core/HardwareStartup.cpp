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

int SavedLevel() { return DisplaySettings::QualityChosen() && !DisplaySettings::QualityForThisRun() ? DisplaySettings::Quality() : -1; }

void Resolve() {
    const char* env = std::getenv("OKAY_QUALITY");
    const hw::Snapshot& s = hw::Current();
    // A level already applied for this run is not "saved": resolve against what the player saved.
    g_resolved = hw::ResolveProfile(s, SavedLevel(), env);
    DisplaySettings::SetDetectedQuality((int)g_resolved.automatic.profile);
    if (g_applyOverride && g_resolved.source == hw::ProfileSource::Override &&
        (!DisplaySettings::QualityForThisRun() || DisplaySettings::Quality() != (int)g_resolved.profile))
        DisplaySettings::SetQualityForThisRun((int)g_resolved.profile);
    const hw::GpuInfo* g = s.BestGpu();
    std::string line = "profile " + ProfileText(g_resolved);
    if (g) line += " - " + g->name;
    line += ", " + std::to_string(s.cpu.logicalThreads) + " threads, " + hw::FormatBytes(s.memory.totalBytes) + " RAM";
    FrameOverlay::HardwareLine() = line;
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

hw::ResolvedProfile Begin(const std::vector<std::pair<std::string, std::string>>& folders, bool applyOverride) {
    g_applyOverride = applyOverride;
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
              " because ", g_resolved.automatic.reason,
              g_resolved.source == hw::ProfileSource::Auto ? "; not applied until the player chooses a level (Settings), or OKAY_QUALITY=auto" : "");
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
}

const hw::ResolvedProfile& Resolved() { return g_resolved; }

} // namespace okay::hwstartup
