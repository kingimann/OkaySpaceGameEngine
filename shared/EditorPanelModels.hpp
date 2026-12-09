#pragma once
// The data six editor panels show, taken out of the editor so that they can run without the editor:
// the OkayUI bodies (okayui/screens/OkayUIEditorPanels.cpp).
//
//   Problems        everything wrong in the open scene, grouped by object, asset or script (editor/ProblemsPanel.cpp builds it)
//   Stats           frame rate, its history and the scene census, plus the culling and batching switches (editor/main.cpp)
//   History         the undo and redo stacks as a list of states (editor/main.cpp)
//   Tags and Layers Project Settings: the tag list, Strict tags and the 32 layer names (editor/main.cpp)
//   Physics         Project Settings: gravity, the step rate, smoothing and the open scene's solver iterations (editor/main.cpp)
//   Profiler        the frame timeline, CPU categories, the diagnosis and the per-section table (editor/main.cpp)
//   Import settings the selected texture's, model's or sound's import settings, Apply and Revert (editor/ProjectPanelUI.cpp)
//   Post-processing Lighting: the look preset, tonemapping, bloom, colour grading, vignette, FXAA, SSAO, depth of field (editor/main.cpp)
//   Player, Rendering  Project Settings: company, version and window size; ambient light and the skybox (editor/main.cpp)
//   Loading screen  Project Settings: the editor's startup splash for the project (logo, accent, background, progress bar)
//   Keyboard Shortcuts, Net, Find in Files, Data Asset, Plugin Manager  the small tool windows (editor/main.cpp, NetSimPanel.cpp,
//                   FindInFiles.cpp, PluginsWindow.cpp)
//   Map Humanoid Bones, Save Manager, Material, Frame time, Input  more tool windows (editor/main.cpp, InputDebugger.hpp)
//   Timers, Input Actions  the scheduler and tween dump (editor/main.cpp) and the input asset editor (InputActionsWindow.hpp)
//
// Standard C++ only: no ImGui, no OkayUI, no engine types. The editor fills a model from its own state each frame, a panel
// version draws it and answers with an intent (what the person asked for), and the editor carries the intent out. The rules
// both versions must agree on (the filter, the grouping, the number format, the row order) live here, once.
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace okaypanels {

// ============================================================================================================================
// Problems
// ============================================================================================================================

enum ProblemSeverity : int { ProblemInfo = 0, ProblemWarning = 1, ProblemError = 2 };

struct ProblemRow {
    std::uint64_t id = 0;
    int severity = ProblemError;            // ProblemSeverity
    std::string code, message, hint;
    std::string objectPath, objectGuid, nodeId;
    std::string group;                      // the object path, script, asset or graph it belongs to ("Scene" when none)
    bool canFix = false;                    // a one-click repair exists
};

struct ProblemsModel {
    std::vector<ProblemRow> rows;
    int errors = 0, warnings = 0, infos = 0;   // totals over every row (the pills show them whatever the filter)
};

/// What the person set on the panel; the host keeps one for the panel's lifetime.
struct ProblemsState {
    char filter[96] = "";
    bool showErr = true, showWarn = true, showInfo = false;
};

/// What the person asked for this frame (indexes into ProblemsModel::rows, -1 = nothing).
struct ProblemsIntent {
    int open = -1;          // a click on a row, or "Go to source" in its right-click menu: select the object, open the script
    int fix = -1;           // "Fix", or "Fix" in the right-click menu
    int copy = -1;          // "Copy message" in the right-click menu: the host puts ProblemCopyText(row) on the clipboard
};

struct ProblemGroup {
    std::string name;
    std::vector<int> rows;                  // indexes into ProblemsModel::rows, in display order
    int errors = 0, warnings = 0;
};

inline const char* ProblemSeverityName(int s) {
    return s == ProblemError ? "Error" : s == ProblemWarning ? "Warning" : "Info";
}

/// Text colour of a row, 0..1.
inline void ProblemSeverityColor(int s, float rgb[3]) {
    if (s == ProblemError)        { rgb[0] = 0.96f; rgb[1] = 0.45f; rgb[2] = 0.42f; }
    else if (s == ProblemWarning) { rgb[0] = 0.95f; rgb[1] = 0.80f; rgb[2] = 0.35f; }
    else                          { rgb[0] = 0.70f; rgb[1] = 0.78f; rgb[2] = 0.88f; }
}

inline std::string ProblemLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

/// The rows that pass the filter, grouped. Rows are ordered by severity (errors first) and then by group, keeping the model's
/// order otherwise; groups come in the order of their first row; the same problem twice (code, message, object, node) is shown once.
inline std::vector<ProblemGroup> GroupProblems(const ProblemsModel& m, const ProblemsState& st) {
    std::vector<int> order((std::size_t)m.rows.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const ProblemRow& x = m.rows[(std::size_t)a];
        const ProblemRow& y = m.rows[(std::size_t)b];
        if (x.severity != y.severity) return x.severity > y.severity;
        return x.group < y.group;
    });
    std::string needle(st.filter, std::find(st.filter, st.filter + sizeof(st.filter), '\0'));
    needle = ProblemLower(needle);
    std::vector<ProblemGroup> groups;
    std::unordered_map<std::string, std::size_t> at;
    std::unordered_set<std::string> seen;
    for (int i : order) {
        const ProblemRow& d = m.rows[(std::size_t)i];
        const int sev = d.severity == ProblemError || d.severity == ProblemWarning ? d.severity : ProblemInfo;   // anything else is a note
        if (sev == ProblemError && !st.showErr) continue;
        if (sev == ProblemWarning && !st.showWarn) continue;
        if (sev == ProblemInfo && !st.showInfo) continue;
        if (!needle.empty()) {
            const std::string hay = ProblemLower(d.message + " " + d.code + " " + d.objectPath + " " + d.hint);
            if (hay.find(needle) == std::string::npos) continue;
        }
        if (!seen.insert(d.code + "\n" + d.message + "\n" + d.objectGuid + "\n" + d.nodeId).second) continue;
        const std::string g = d.group.empty() ? std::string("Scene") : d.group;
        auto it = at.find(g);
        if (it == at.end()) { it = at.emplace(g, groups.size()).first; groups.push_back(ProblemGroup{g, {}, 0, 0}); }
        ProblemGroup& pg = groups[it->second];
        pg.rows.push_back(i);
        if (sev == ProblemError) ++pg.errors;
        else if (sev == ProblemWarning) ++pg.warnings;
    }
    return groups;
}

/// The dim line above a group: its name, how many rows, and "error" or "warning" when it has one.
inline std::string ProblemGroupHeader(const ProblemGroup& g) {
    char tail[32];
    std::snprintf(tail, sizeof(tail), "    %d%s", (int)g.rows.size(), g.errors ? "  error" : g.warnings ? "  warning" : "");
    return g.name + tail;
}

inline std::string ProblemRowText(const ProblemRow& d) { return std::string(ProblemSeverityName(d.severity)) + "   " + d.message; }

/// The tooltip of a row: the message, the hint and the code, a blank line between each.
inline std::string ProblemRowTooltip(const ProblemRow& d) {
    std::string tip = d.message;
    if (!d.hint.empty()) tip += "\n\n" + d.hint;
    if (!d.code.empty()) tip += "\n\n" + d.code;
    return tip;
}

/// What "Copy message" puts on the clipboard.
inline std::string ProblemCopyText(const ProblemRow& d) {
    std::string s = std::string(ProblemSeverityName(d.severity)) + ": " + d.message;
    if (!d.group.empty()) s = d.group + ": " + s;
    if (!d.hint.empty()) s += "\n" + d.hint;
    if (!d.code.empty()) s += " [" + d.code + "]";
    return s;
}

inline const char* ProblemsEmptyText(const ProblemsModel& m) {
    return m.errors + m.warnings + m.infos == 0 ? "Nothing is wrong in this scene." : "Nothing matches this filter.";
}

// ============================================================================================================================
// Stats
// ============================================================================================================================

struct StatCounter { std::string name; int value = 0; };

/// The frame-rate history: the last 120 frames, a ring.
struct FpsHistory {
    static constexpr int kCount = 120;
    float values[kCount] = {};
    int head = 0;                           // the next slot to write; also the oldest value
    void Push(float fps) { values[head] = fps; head = (head + 1) % kCount; }
};

struct StatsModel {
    float framerate = 0.0f;                 // frames per second now
    const FpsHistory* history = nullptr;
    std::vector<StatCounter> counters;      // shown two to a row
    bool* frustumCulling = nullptr;         // the four switches, edited in place (null: not shown)
    bool* occlusionCulling = nullptr;
    bool* staticBatching = nullptr;
    bool* dynamicBatching = nullptr;
    bool gpuSkinning = false;
};

/// What the person asked for this frame.
struct StatsIntent {
    bool changed = false;                   // a switch was flipped (already written through its pointer)
    bool copy = false;                      // "Copy stats" in the census's right-click menu: StatsCopyText goes to the clipboard
};

struct FpsSummary { float min = 0.0f, max = 0.0f, avg = 0.0f, scale = 75.0f; int count = 0; };

/// min, max and average over the history slots that hold a frame (> 0), and the plot's top: 20% above the highest, at least 75.
inline FpsSummary SummarizeFps(const FpsHistory& h) {
    FpsSummary s; float sum = 0.0f; s.min = 1e9f;
    for (float v : h.values) if (v > 0.0f) { s.min = std::min(s.min, v); s.max = std::max(s.max, v); sum += v; ++s.count; }
    if (!s.count) s.min = 0.0f;
    s.avg = s.count ? sum / (float)s.count : 0.0f;
    s.scale = s.max * 1.2f < 75.0f ? 75.0f : s.max * 1.2f;
    return s;
}

/// The colour of the big number: green from 55 FPS, amber from 30, red below.
inline void FpsColor(float fps, float rgb[3]) {
    if (fps >= 55.0f)      { rgb[0] = 0.45f; rgb[1] = 0.85f; rgb[2] = 0.55f; }
    else if (fps >= 30.0f) { rgb[0] = 0.95f; rgb[1] = 0.78f; rgb[2] = 0.35f; }
    else                   { rgb[0] = 0.96f; rgb[1] = 0.45f; rgb[2] = 0.42f; }
}

/// A census number: 12, 12.3k from 10,000, 1.2M from a million.
inline void FormatStatNumber(int v, char* out, std::size_t n) {
    if (v >= 1000000)    std::snprintf(out, n, "%.1fM", v / 1e6);
    else if (v >= 10000) std::snprintf(out, n, "%.1fk", v / 1e3);
    else                 std::snprintf(out, n, "%d", v);
}

inline std::string StatsCopyText(const StatsModel& m) {
    char line[96];
    std::snprintf(line, sizeof(line), "FPS %.0f (%.2f ms)\n", m.framerate, m.framerate > 0 ? 1000.0f / m.framerate : 0.0f);
    std::string s = line;
    for (const StatCounter& c : m.counters) { std::snprintf(line, sizeof(line), "%s: %d\n", c.name.c_str(), c.value); s += line; }
    return s;
}

inline const char* kOcclusionTip = "Skip meshes hidden behind an Occluder. Off, or with no Occluder\nin the scene, nothing extra is hidden.";
inline const char* kBatchingTip = "Skip meshes the camera (or the sun's shadow map) can't see.\nTurn off only to check whether culling hides something it shouldn't.";
inline const char* kStatsFooter = "Sky, lighting, post FX and debug view moved to the Lighting tab.";

// ============================================================================================================================
// History (undo and redo)
// ============================================================================================================================

struct HistoryModel {
    std::vector<std::string> undoNames;     // most recent first; may be shorter than undoDepth
    std::vector<std::string> redoNames;     // the next redo first
    int undoDepth = 0, redoDepth = 0;
};

enum HistoryKind : int { HistoryAhead = -1, HistoryCurrent = 0, HistoryBehind = 1 };

struct HistoryRow {
    std::string label;                      // "After: Move", "Current state", "Before: Rename"
    int kind = HistoryCurrent;              // HistoryKind
    int steps = 0;                          // redos (ahead) or undos (behind) to get there
};

/// The rows top to bottom: future states newest-forward first, then the current state, then the past, most recent first.
inline std::vector<HistoryRow> HistoryRows(const HistoryModel& m) {
    std::vector<HistoryRow> rows;
    for (int i = m.redoDepth; i >= 1; --i)
        rows.push_back({"After: " + ((std::size_t)i <= m.redoNames.size() ? m.redoNames[(std::size_t)i - 1] : std::string("Edit")), HistoryAhead, i});
    rows.push_back({"Current state", HistoryCurrent, 0});
    for (int i = 1; i <= m.undoDepth; ++i)
        rows.push_back({"Before: " + ((std::size_t)i <= m.undoNames.size() ? m.undoNames[(std::size_t)i - 1] : std::string("Edit")), HistoryBehind, i});
    return rows;
}

/// What the person asked for this frame. The host applies `undo` undos then `redo` redos (one of them is zero).
struct HistoryIntent {
    int undo = 0, redo = 0;
    int copy = -1;                          // "Copy name" in a row's right-click menu: the row index into HistoryRows
};

inline std::string HistoryStatusText(const HistoryModel& m) {
    char b[64];
    std::snprintf(b, sizeof(b), "%d behind  \xE2\x80\xA2  %d ahead", m.undoDepth, m.redoDepth);
    return b;
}

inline const char* kHistoryEmpty = "No edits yet \xE2\x80\x94 changes will appear here.";

// ============================================================================================================================
// Tags and Layers (Project Settings)
// ============================================================================================================================

constexpr int kLayerCount = 32;
constexpr std::size_t kTagBufSize = 64 * 4 + 1;       // okay::Tags::kMaxLength characters of up to four bytes, and the terminator
constexpr std::size_t kLayerBufSize = 32 * 4 + 1;     // okay::Layers::kMaxNameLength likewise

struct TagRow { std::string name; int used = 0; };   // a custom tag and how many objects of the open scene carry it
struct LayerRow {
    std::string name;                   // the layer's name ("" = unnamed)
    std::string defaultName;            // its built-in name ("" for most)
};

struct TagsLayersModel {
    bool strict = false;                // Tags::Strict
    std::vector<std::string> builtin;   // always there, cannot be renamed or removed
    std::vector<TagRow> custom;
    std::vector<std::string> unlisted;  // tags the open scene uses that the list lacks
    std::vector<LayerRow> layers;       // kLayerCount of them
};

/// What the panel keeps between frames. The host writes the error lines after it carried out an intent.
struct TagsLayersState {
    char newTag[kTagBufSize] = "";      // the "new tag name" field
    char renameBuf[kTagBufSize] = "";   // the open rename popup's field
    int renaming = -1;                  // the custom tag whose rename popup is open
    bool closeRename = false;           // the host renamed it: the popup closes on the next frame
    std::string tagError, renameError, layerError;
    int layerErrorAt = -1;
    char layerBuf[kLayerCount][kLayerBufSize] = {};   // the layer fields' text while they are edited (the OkayUI version)
};

/// What the person asked for this frame (-1 = nothing). The host validates, saves the project and sets the errors in the state.
struct TagsLayersIntent {
    int strict = -1;                    // 0 or 1: set Strict tags
    bool addUnlisted = false;           // "Add them": put every unlisted tag on the list
    bool addTag = false;                // "Add tag" or Enter: add state.newTag (clear it and the error on success)
    int removeTag = -1;                 // a custom tag's Remove
    int renameTag = -1;                 // a custom tag's rename popup: rename it to renameTo
    std::string renameTo;
    int renameLayer = -1;               // a layer field committed (Enter, or the field left after an edit): rename it to layerName
    std::string layerName;
    int resetLayer = -1;                // a layer's Reset: back to its default name
    bool resetAllLayers = false;
};

inline const char* kStrictTagsTip =
    "On: only tags on this list can be given to an object (the Inspector, scripts and SetTag refuse the rest),\nso a typo such as \"Enmey\" is caught. Off: any text is a valid tag.";
inline const char* kRemoveTagTip = "Take it off the list. Objects that carry it keep it.";

/// "2 tags in this scene are not on the list: Enemy, Boss" (the first four names, then "...").
inline std::string UnlistedTagsText(const std::vector<std::string>& unlisted) {
    std::string names;
    for (std::size_t i = 0; i < unlisted.size() && i < 4; ++i) names += (i ? ", " : "") + unlisted[i];
    if (unlisted.size() > 4) names += ", ...";
    const bool one = unlisted.size() == 1;
    return std::to_string(unlisted.size()) + " tag" + (one ? "" : "s") + " in this scene " + (one ? "is" : "are") + " not on the list: " + names;
}
inline std::string BuiltinTagsText(const std::vector<std::string>& builtin) {
    std::string b;
    for (const std::string& t : builtin) b += (b.empty() ? "" : "  ") + t;
    return "Built in: " + b;
}
inline std::string TagUseText(int used) { return std::to_string(used) + " object" + (used == 1 ? "" : "s"); }
/// The hint a layer field shows while empty: its built-in name, or "Layer N".
inline std::string LayerHint(int i, const LayerRow& r) { return r.defaultName.empty() ? "Layer " + std::to_string(i) : r.defaultName; }
/// A layer has a Reset button when it is named and the name is not its built-in one.
inline bool LayerCanReset(const LayerRow& r) { return !r.name.empty() && r.name != r.defaultName; }
inline std::string LayerErrorText(const TagsLayersState& st) { return "Layer " + std::to_string(st.layerErrorAt) + ": " + st.layerError; }
/// Copy `src` into a fixed buffer, cut at a whole UTF-8 character.
inline void CopyToBuf(char* dst, std::size_t n, const std::string& src) {
    if (n == 0) return;
    std::size_t k = std::min(src.size(), n - 1);
    while (k > 0 && k < src.size() && ((unsigned char)src[k] & 0xC0) == 0x80) --k;
    std::copy(src.begin(), src.begin() + (std::ptrdiff_t)k, dst);
    dst[k] = '\0';
}

// ============================================================================================================================
// Physics (Project Settings)
// ============================================================================================================================

struct PhysicsSettingsModel {
    float* gravity2D = nullptr;         // float[2], edited in place
    float* gravity3D = nullptr;         // float[3], edited in place
    float* stepsPerSecond = nullptr;    // edited in place (the host clamps it, ClampStepsPerSecond)
    bool* smooth = nullptr;             // edited in place
    int solverIterations = 10;          // the open scene's
};

struct PhysicsSettingsIntent {
    bool gravityChanged = false;        // a gravity cell changed (written through its pointer)
    bool rateChanged = false;           // steps per second changed (written; the host clamps, applies and saves)
    bool smoothChanged = false;         // the smoothing box (written; the host applies and saves)
    int solverIterations = -1;          // 4..30: set the solver iterations
    bool apply = false;                 // "Apply to current scene"
};

inline const char* kStepRateTip = "How many times a second physics runs. 50 is the usual rate.\nA drop lands in the same place at a low frame rate and a high one.\nSaved with the project.";
inline const char* kSmoothTip = "Draw each body part way between its last two physics steps,\nso motion stays smooth when the frame rate and the step rate differ.";
inline const char* kIterationsTip = "How many times the solver repeats each step: more holds tall stacks and long joint chains stiffer\n(costs time). 10 suits most scenes.";
inline const char* kPhysicsSolverHeading = "Physics solver of the open scene (saved with the scene)";

/// The step rate the editor accepts: 1 to 500 a second (anything else, NaN included, is pulled into that range; NaN is 50).
inline float ClampStepsPerSecond(float hz) { return !(hz == hz) ? 50.0f : hz < 1.0f ? 1.0f : hz > 500.0f ? 500.0f : hz; }

/// Dear ImGui's default item width: 65% of the window (a panel's body plus the editor's 16-pixel padding on each side).
inline float DefaultItemWidth(float bodyWidth) { return std::floor((bodyWidth + 32.0f) * 0.65f); }

// ============================================================================================================================
// Profiler
// ============================================================================================================================

struct ProfilerSection {
    std::string name;
    double self = 0.0, inclusive = 0.0;  // ms
    int calls = 0, depth = 0;
    double min = 0.0, avg = 0.0, max = 0.0;   // self ms over the recorded window
};

/// One picture of the editor's texture library (Render/TextureAsset.hpp), a row of the Profiler's Textures section.
struct ProfilerTexture {
    std::string path;                    // the row shows the file name, the tooltip the whole path
    int width = 0, height = 0, mipLevels = 0;
    double megabytes = 0.0;
    std::string kind;                    // "in memory", "normal", "colour" or "data"
};
/// The Textures section: what the host's library says now.
struct ProfilerTextures {
    std::string line;                    // the summary line (the library's overlay line)
    bool overBudget = false;
    bool hotReload = false;
    unsigned long long reloads = 0, trimmed = 0;
    std::vector<ProfilerTexture> rows;
};

struct ProfilerModel {
    bool* paused = nullptr;              // edited in place (null: not shown)
    int* selected = nullptr;             // the scrubbed frame, edited in place (-1 = the latest)
    std::vector<float> total, gpu;       // ms per frame, oldest first (the same length)
    double lastFrameMs = 0.0, avg = 0.0, peak = 0.0;
    // the frame shown (the latest, or the scrubbed one while paused)
    double frameMs = 0.0, cpuMs = 0.0, gpuMs = 0.0;
    int meshes = 0, triangles = 0, particles = 0;
    double scriptsMs = 0.0, physicsMs = 0.0, renderMs = 0.0;   // the CPU categories' self time
    std::vector<ProfilerSection> sections;                       // the shown frame's sections, in the profiler's order
    bool playing = false;
    /// Fills the Textures section; asked only while that section is open (null: no Textures section).
    std::function<void(ProfilerTextures&)> textures;
};

struct ProfilerIntent {
    bool pauseChanged = false;           // written through `paused`
    bool selectChanged = false;          // written through `selected`
    bool copyCsv = false;                // "Copy CSV": ProfilerCsv goes to the clipboard
};

inline const char* kProfilerHelp =
    "Self ms  = time spent in this section, NOT counting nested sections.\n"
    "Total ms = time including everything it called (indented = nested).\n"
    "%        = share of this frame's CPU.\n"
    "Calls    = how many times it ran this frame.\n"
    "Avg/Max  = over the recorded window.\n"
    "Red rows are 'hot' (>30% of CPU) \xE2\x80\x94 start optimising there.";
inline const char* const kProfilerColumns[7] = {"Section", "Self ms", "Total ms", "%", "Calls", "Avg", "Max"};

/// The top of the timeline graphs: 15% above the peak, or 33.4 ms (30 FPS) before there is one.
inline float ProfilerGraphTop(const ProfilerModel& m) { return (float)(m.peak > 0.0 ? m.peak * 1.15 : 33.4); }
inline int ProfilerFrameCount(const ProfilerModel& m) { return (int)std::min(m.total.size(), m.gpu.size()); }
/// While running the scrub position is the latest frame (-1); once paused it starts at the newest frame and stays in range.
inline void ProfilerFixSelection(ProfilerModel& m) {
    if (!m.selected) return;
    const int n = ProfilerFrameCount(m);
    if (!m.paused || !*m.paused) { *m.selected = -1; return; }
    if (*m.selected < 0 || *m.selected >= n) *m.selected = n - 1;
}
inline double ProfilerOtherMs(const ProfilerModel& m) {
    const double o = m.cpuMs - m.scriptsMs - m.physicsMs - m.renderMs;
    return o > 0.0 ? o : 0.0;
}
inline std::string ProfilerOverlay(const ProfilerModel& m) {
    char b[96]; std::snprintf(b, sizeof(b), "%.2f ms   %.0f FPS", m.lastFrameMs, m.lastFrameMs > 0.001 ? 1000.0 / m.lastFrameMs : 0.0);
    return b;
}
/// "Scripts 1.20 ms (35%)" and the bar's fill (the share of this frame's CPU).
inline std::string ProfilerBarText(const char* label, double ms, double cpu, float* frac) {
    const float f = cpu > 0.0001 ? (float)(ms / cpu) : 0.0f;
    if (frac) *frac = f;
    char t[64]; std::snprintf(t, sizeof(t), "%s %.2f ms (%.0f%%)", label, ms, f * 100.0f);
    return t;
}
/// The plain-language diagnosis under the bars.
inline std::string ProfilerDiagnosis(const ProfilerModel& m) {
    const double sc = m.scriptsMs, ph = m.physicsMs, rd = m.renderMs, ot = ProfilerOtherMs(m);
    const char* cat = "Scripts"; double cm = sc;
    if (ph > cm) { cm = ph; cat = "Physics"; }
    if (rd > cm) { cm = rd; cat = "Render"; }
    if (ot > cm) { cm = ot; cat = "Other (engine/UI)"; }
    std::string top; double hs = 0.0;
    for (const ProfilerSection& s : m.sections) if (s.self > hs) { hs = s.self; top = s.name; }
    std::string d;
    if (m.frameMs < 0.001) d = "Waiting for frames...";
    else if (m.gpuMs > m.cpuMs * 1.3) d = "GPU-bound: rendering dominates. Lower resolution/AA, fewer triangles, or simpler shaders.";
    else if (m.cpuMs > m.gpuMs * 1.3) d = "CPU-bound: " + std::string(cat) + " is heaviest" + (top.empty() ? "" : " (top: " + top + ").");
    else d = "Balanced CPU/GPU.";
    if (m.frameMs > 0.001) {
        const double fps = 1000.0 / m.frameMs;
        if (fps >= 58) d += "  Running smoothly (60+ FPS).";
        else if (fps >= 28) d += "  ~30 FPS.";
        else d += "  Below 30 FPS \xE2\x80\x94 optimise the heaviest section above.";
    }
    return d;
}
/// The table's rows: the sections by self time, heaviest first (ties keep the profiler's order).
inline std::vector<int> ProfilerRows(const ProfilerModel& m) {
    std::vector<int> r(m.sections.size());
    for (std::size_t i = 0; i < r.size(); ++i) r[i] = (int)i;
    std::stable_sort(r.begin(), r.end(), [&](int a, int b) { return m.sections[(std::size_t)a].self > m.sections[(std::size_t)b].self; });
    return r;
}
/// A hot section (red): more than 30% of a frame that took more than half a millisecond of CPU.
inline bool ProfilerHot(const ProfilerModel& m, const ProfilerSection& s) { return s.self > m.cpuMs * 0.30 && m.cpuMs > 0.5; }
/// The seven cells of a row: name, self, total, %, calls, avg, max.
inline void ProfilerCells(const ProfilerModel& m, const ProfilerSection& s, char cells[6][24]) {
    const float frac = m.cpuMs > 0.0001 ? (float)(s.self / m.cpuMs) : 0.0f;
    std::snprintf(cells[0], 24, "%.3f", s.self);
    std::snprintf(cells[1], 24, "%.3f", s.inclusive);
    std::snprintf(cells[2], 24, "%.0f%%", frac * 100.0f);
    std::snprintf(cells[3], 24, "%d", s.calls);
    std::snprintf(cells[4], 24, "%.3f", s.avg);
    std::snprintf(cells[5], 24, "%.3f", s.max);
}
inline const char* kProfilerOverBudget = "Over the texture budget: unused pictures are let go of.";
inline const char* const kProfilerTextureColumns[5] = {"Texture", "Size", "Mips", "MB", "Kind"};
/// "Hot reload on, 3 reloaded, 1 let go of for the budget".
inline std::string ProfilerTexturesNote(const ProfilerTextures& t) {
    char b[128];
    std::snprintf(b, sizeof(b), "Hot reload %s, %llu reloaded, %llu let go of for the budget", t.hotReload ? "on" : "off", t.reloads, t.trimmed);
    return b;
}
/// The file name of a path (after the last / or \\).
inline std::string ProfilerTextureName(const std::string& path) {
    const std::size_t k = path.find_last_of("/\\");
    return k == std::string::npos ? path : path.substr(k + 1);
}

inline std::string ProfilerCsv(const ProfilerModel& m) {
    std::string csv = "Section,Self ms,Total ms,Calls,Avg ms,Min ms,Max ms\n";
    for (const ProfilerSection& s : m.sections) {
        char line[256];
        std::snprintf(line, sizeof(line), "%s,%.4f,%.4f,%d,%.4f,%.4f,%.4f\n", s.name.c_str(), s.self, s.inclusive, s.calls, s.avg, s.min, s.max);
        csv += line;
    }
    return csv;
}
inline const char* ProfilerEmptyText(const ProfilerModel& m) {
    return m.playing ? "Collecting samples..." : "Press Play to time Scripts/Physics; the editor render is always timed.";
}

// ============================================================================================================================
// Import settings (the Project panel's inspector for a texture, a model or a sound)
// ============================================================================================================================

enum ImportKind : int { ImportNone = 0, ImportTexture = 1, ImportModel = 2, ImportAudio = 3 };

/// The values the panel edits, copied from and back to the engine's okay::ImportSettings (and, for a texture, its okay::TextureSettings
/// extra keys) by the host (editor/ProjectPanelUI.cpp).
struct ImportFields {
    int kind = ImportNone;
    int maxSize = 2048;                  // texture: 0 (no limit) or one of kImportSizes
    bool sRGB = true, normalMap = false; // texture: Kind (colour, normal map, data), ImportTexKindIndex
    int filter = 2, wrap = 0;            // texture: Point, Bilinear, Trilinear; Repeat, Clamp, Mirror
    int anisotropy = 8;                  // texture: with Trilinear, more than 1 shows as Anisotropic (ImportFilterIndex)
    bool mipmaps = true;
    int mipFilter = 0;                   // texture: Box, Kaiser
    bool compress = false;               // texture: compress on the GPU
    int compression = 0;                 // texture: Auto, BC1, BC3, BC4, BC5
    float scale = 1.0f;                  // model
    int normals = 0;                     // model: from the file, calculated (smooth), flat
    float smoothingAngle = 60.0f;        // model, for calculated normals
    bool importAnimations = true;
    int loadMode = 0;                    // audio: load the whole file, read it while it plays
    bool forceMono = false;
};

struct ImportSettingsModel {
    ImportFields* edit = nullptr;        // edited in place
    ImportFields original;               // what is saved (Apply and Revert are enabled while edit differs from it)
    bool newer = false;                  // written by a newer editor: shown, not changed
    bool showSampler = true;             // texture Kind, filter, wrap, mipmaps and compression (every renderer reads them)
    std::string loadedNote;              // texture: what is loaded now ("Loaded: 1024 x 1024, ..."; "" = not loaded)
    std::string toolMessage;             // texture: what the last "Generate mipmaps / compress" of this file said ("" = nothing)
};

/// What the panel keeps between frames: the message of a failed Apply (the host sets it and showFail when saving fails), and the
/// choices of the texture tools ("Mipmaps and compression": writes a .dds next to the picture).
struct ImportSettingsState {
    std::string failMsg;
    bool showFail = false;               // open the failure popup on the next frame
    int ddsOut = 1;                      // Mipmaps (DDS, full quality), Mipmaps + compressed
    int ddsFilter = 1;                   // Box, Lanczos, Kaiser
    bool ddsColour = true, ddsNormal = false, ddsCutout = false;
};

struct ImportSettingsIntent {
    bool changed = false;                // a value changed (written through edit)
    bool apply = false;                  // "Apply": save edit next to the asset
    bool revert = false;                 // "Revert": edit back to original
    bool generate = false;               // "Generate mipmaps / compress": write the .dds with the state's choices
};

inline const int kImportSizes[11] = {0, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384};
inline const char* const kImportSizeNames[11] = {"No limit", "32", "64", "128", "256", "512", "1024", "2048", "4096", "8192", "16384"};
inline const char* const kImportKindNames[3] = {"Colour (sRGB)", "Normal map", "Data (linear: masks, roughness)"};
inline const char* const kImportFilterNames[4] = {"Point (pixels)", "Bilinear (smooth)", "Trilinear (smooth + mips)", "Anisotropic (sharp at angles)"};
inline const int kImportAnisoLevels[4] = {2, 4, 8, 16};
inline const char* const kImportAnisoNames[4] = {"2x", "4x", "8x", "16x"};
inline const char* const kImportWrapNames[3] = {"Repeat", "Clamp", "Mirror"};
inline const char* const kImportMipFilterNames[2] = {"Box (sharp)", "Kaiser (smoother, less shimmer)"};
inline const char* const kImportFormatNames[5] = {"Auto (BC1 / BC3 / BC5)", "BC1 (colour, no alpha)", "BC3 (colour + alpha)", "BC4 (one channel)", "BC5 (two channels, normal maps)"};
inline const char* const kImportDdsOutNames[2] = {"Mipmaps (DDS, full quality)", "Mipmaps + compressed (BC1/BC3/BC5 DDS)"};
inline const char* const kImportDdsFilterNames[3] = {"Box (fast)", "Lanczos (sharper)", "Kaiser (smooth)"};
inline const char* const kImportNormalsNames[3] = {"From the file", "Calculate (smooth)", "Flat (faceted)"};
inline const char* const kImportLoadNames[2] = {"Load the whole file", "Read it while it plays"};
inline const char* kImportHeading = "IMPORT SETTINGS";
inline const char* kImportNewerNote = "Made by a newer editor. Shown, but not changed here.";
inline const char* kImportSavedNote = "Saved next to the asset.";
inline const char* kImportToolsHeading = "MIPMAPS AND COMPRESSION";
inline const char* kImportCompressNote = "Less video memory, slightly softer. Kept in .okaycache next to the picture. OpenGL and Direct3D 11 keep "
                                         "it compressed; software and Direct3D 12 decode it. BC7 is not written yet.";

/// The "Largest side" list's row for a size (an unknown size shows as 2048, the default).
inline int ImportSizeIndex(int maxSize) {
    for (int i = 0; i < 11; ++i) if (kImportSizes[i] == maxSize) return i;
    return 7;
}
/// A texture's Kind row: 0 colour (sRGB), 1 normal map, 2 data (linear); and choosing one.
inline int ImportTexKindIndex(const ImportFields& e) { return e.normalMap ? 1 : e.sRGB ? 0 : 2; }
inline void ImportSetTexKind(ImportFields& e, int k) { e.normalMap = k == 1; e.sRGB = k == 0; }
/// The Filter row: Point, Bilinear, Trilinear, or Anisotropic (Trilinear with more than one anisotropy sample); and choosing one
/// (Anisotropic starts at 8x, Trilinear sets one sample, Point and Bilinear keep the level).
inline int ImportFilterIndex(const ImportFields& e) { return (e.filter == 2 && e.anisotropy > 1) ? 3 : e.filter; }
inline void ImportSetFilter(ImportFields& e, int fi) {
    e.filter = fi == 3 ? 2 : fi;
    if (fi == 3 && e.anisotropy < 2) e.anisotropy = 8;
    if (fi == 2) e.anisotropy = 1;
}
/// The Anisotropy row for a level (an unknown level shows as 8x).
inline int ImportAnisoIndex(int level) {
    for (int i = 0; i < 4; ++i) if (kImportAnisoLevels[i] == level) return i;
    return 2;
}
/// A combo's field width in the import panel: as wide as its longest choice (`widest`, plus the frame padding on both sides and the
/// arrow button, one frame tall), but never wider than the panel's room left of its label, and never under 160 pixels (a fixed
/// 160 showed "Load the whole fi").
/// The one rule for a combo's field width anywhere in the editor: its longest choice (`widest`) plus the frame padding on both
/// sides and the arrow button (one frame tall), at least `minW`, and never wider than the room left of its label (`avail` minus
/// the label and the gap; never below 0).
inline float ComboFieldWidth(float widest, float framePadX, float frameH, float avail, float labelW, float innerX, float minW = 0.0f) {
    return std::min(std::max(minW, widest + framePadX * 2.0f + frameH), std::max(0.0f, avail - labelW - innerX));
}
/// The import panel's: the same, but never under 160 pixels (a fixed 160 showed "Load the whole fi").
inline float ImportComboWidth(float widest, float framePadX, float frameH, float avail, float labelW, float innerX) {
    return std::max(160.0f, ComboFieldWidth(widest, framePadX, frameH, avail, labelW, innerX));
}
/// Buttons laid out in rows that wrap: true when an item `w` wide still fits after the one ending at `lastRight` (with `spacing`
/// between them) inside `regionRight`; else it starts the next row.
inline bool FitsOnLine(float lastRight, float spacing, float w, float regionRight) { return lastRight + spacing + w <= regionRight + 0.5f; }
/// The same settings as far as the panel shows them (the fields of the asset's kind).
inline bool ImportSame(const ImportFields& a, const ImportFields& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case ImportTexture: return a.maxSize == b.maxSize && a.sRGB == b.sRGB && a.normalMap == b.normalMap && a.filter == b.filter &&
                                   a.anisotropy == b.anisotropy && a.wrap == b.wrap && a.mipmaps == b.mipmaps && a.mipFilter == b.mipFilter &&
                                   a.compress == b.compress && a.compression == b.compression;
        case ImportModel: return a.scale == b.scale && a.normals == b.normals && a.smoothingAngle == b.smoothingAngle && a.importAnimations == b.importAnimations;
        case ImportAudio: return a.loadMode == b.loadMode && a.forceMono == b.forceMono;
        default: return true;
    }
}

// ============================================================================================================================
// Post-processing (the Lighting window's first section)
// ============================================================================================================================

/// The open scene's post-processing values (scene render settings), copied in and back by the host.
struct PostValues {
    bool filmic = true;                  // Filmic Rendering (linear lighting + tonemap)
    float exposure = 1.0f;
    int tonemap = 1;                     // None, ACES, Filmic
    bool bloom = false;
    float bloomThreshold = 1.0f, bloomIntensity = 0.6f, bloomRadius = 1.0f, bloomSoftness = 0.5f;
    bool grading = false;
    float temperature = 0.0f, tint = 0.0f, saturation = 1.0f, contrast = 1.0f;
    float lift[3] = {0, 0, 0}, gamma[3] = {0, 0, 0}, gain[3] = {0, 0, 0};
    float vignette = 0.0f, vignetteSmooth = 0.5f;
    bool fxaa = false, ssao = false;
    float ssaoRadius = 0.5f, ssaoIntensity = 1.0f, ssaoPower = 1.0f;
    bool dof = false;
    float dofFocus = 10.0f, dofRange = 5.0f;
    // Camera effects (OkayRenderer; Scene::RenderSettings::PostSettings)
    bool autoExposure = false;
    float exposureCompensation = 0.0f, adaptationSpeed = 1.5f;
    std::string gradingLut;
    float lutStrength = 1.0f;
    float dofFStop = 0.0f, dofFocalLength = 50.0f, dofSensorHeight = 24.0f;
    bool motionBlur = false;
    float motionBlurShutter = 0.5f;
    float filmGrain = 0.0f, grainSize = 1.0f;
    bool lensFlare = true;
    float lensFlareStrength = 1.0f;
};

struct PostProcessModel {
    PostValues* v = nullptr;             // edited in place
    std::vector<std::string> presets;    // the look presets ("Sunset", "Night", ...)
    bool chainActive = false;            // the GPU post chain runs (okay::PostActive)
    std::string vignetteNote, ssaoNote, dofNote;   // what the current renderer does not draw ("" = nothing to say)
    bool rendererNote = true;            // the closing note about the old renderers (kPostRendererNote); the host turns it off while the renderer in use draws all of this
};

struct PostProcessIntent {
    bool changed = false;                // a value changed (written through v): the scene is dirty
    int preset = -1;                     // a look preset was chosen (index into presets)
    bool reset = false;                  // "Reset": the host pushes an undo step and resets the look
};

inline const char* kLookPresetTip = "Ready-made looks: fills the post-processing, sky, fog and weather settings\n(Sunset / Night / Foggy morning / Storm also aim the sun light).";
inline const char* kLookResetTip = "Post-processing off, Colour sky, no fog, no weather. The sky gradient colours are kept.";
inline const char* kFilmicTip = "Gamma-correct pipeline: lighting in linear space, a tonemap roll-off and sRGB output.\nOn by default; off gives the legacy flat response (and no tonemap curve).";
inline const char* const kTonemapNames[3] = {"None", "Punchy filmic", "Soft filmic"};   // saved as 0 / 1 / 2 (frozen); 1 is the ACES fit, 2 Hable's curve
inline const char* kTonemapTip = "How highlights above white roll off (needs Filmic Rendering).\nPunchy filmic = more contrast, Soft filmic = a softer shoulder, None = clip.";
inline const char* kBloomThresholdTip = "Brightness a pixel must exceed to glow (with Filmic Rendering, 1 = white).";
inline const char* kBloomSoftnessTip = "Softens the edge of the Threshold, so glow fades in instead of popping on.\n0 = the hard cut (the old look). OpenGL and Direct3D 11.";
inline const char* kTemperatureTip = "Cool (blue) to warm (orange).";
inline const char* kLiftTip = "Raises or lowers the blacks, per channel.";
inline const char* kGammaTip = "Brightens or darkens the mid-tones, per channel.";
inline const char* kGainTip = "Scales the whites, per channel.";
inline const char* kVignetteTip = "Darken the frame's edges and corners. 0 = off. Drawn by the post chain when it runs,\notherwise as an overlay that looks the same on every renderer.";
inline const char* kSsaoPowerTip = "Shapes the shadow. 1 = the old look. Higher: only deep creases get dark, edges stay crisp.\nLower: a wider, lighter shadow.";
inline const char* kDofRangeTip = "How far either side of the focus distance stays sharp.";
inline const char* kPostRendererNote = "Linear lighting is not drawn on Direct3D 12 or the software renderer. Exposure, the tonemap curve, bloom, colour grading and anti-aliasing in this section are not drawn on Direct3D 12. The vignette amount is drawn on every renderer. The software renderer also has its own switches under Rendering below; the scene settings here take effect there too.";
inline const char* PostChainText(bool active) { return active ? "GPU post chain: on" : "GPU post chain: off (the frame is untouched)"; }

// ============================================================================================================================
// Player and Rendering (Project Settings)
// ============================================================================================================================

constexpr std::size_t kProjectTextSize = 64;   // ProjectSettings::company and ::version are char[64]

struct PlayerSettingsModel {
    char* company = nullptr;             // char[companySize], edited in place
    std::size_t companySize = kProjectTextSize;
    char* version = nullptr;             // char[versionSize], edited in place
    std::size_t versionSize = kProjectTextSize;
    int* width = nullptr;                // the default window size, edited in place
    int* height = nullptr;
};

struct PlayerSettingsIntent { bool changed = false; };

struct RenderingSettingsModel {
    float* ambient = nullptr;            // 0..1, edited in place
    bool* skybox = nullptr;              // edited in place
};

struct RenderingSettingsIntent {
    bool changed = false;
    bool apply = false;                  // "Apply to current scene"
};

// ============================================================================================================================
// Loading screen (Project Settings: the editor's startup splash for this project)
// ============================================================================================================================

struct LoadingScreenModel {
    char* logo = nullptr;                // the logo PNG's path, char[logoSize], edited in place ("" = the built-in cube)
    std::size_t logoSize = 0;
    bool* accentOverride = nullptr;      // a custom accent colour, edited in place
    float* accent = nullptr;             // float[3]
    float* bgTop = nullptr;              // float[3]: the background's top and bottom colours
    float* bgBottom = nullptr;
    bool* showBar = nullptr;             // show the progress bar
};

struct LoadingScreenIntent {
    bool changed = false;                // a value changed (written through the pointers; "Clear" empties the logo)
    bool browse = false;                 // "..." (Browse...): the host opens a file dialog for the logo
};

inline const char* kLoadingScreenNote = "Customize the editor's startup splash for this project.\nChanges apply the next time the editor opens the project.";
inline const char* kSplashLogoHint = "Logo image (PNG) \xE2\x80\x94 blank = built-in cube";

// ============================================================================================================================
// Keyboard Shortcuts (Help > Keyboard Shortcuts): every binding in one searchable place, grouped by the panel it applies to
// ============================================================================================================================

struct ShortcutRow { const char* keys; const char* what; };
struct ShortcutSection { const char* title; std::vector<ShortcutRow> rows; };

/// The editor's bindings, in the order the window lists them.
inline const std::vector<ShortcutSection>& KeyboardShortcuts() {
    static const std::vector<ShortcutSection> s = {
        {"General", {
            {"Ctrl+P",        "Play / Stop"},
            {"Ctrl+S",        "Save scene"},
            {"Ctrl+Alt+S",    "Save project (everything)"},
            {"Ctrl+Shift+S",  "Save scene as..."},
            {"Ctrl+O",        "Open scene"},
            {"Ctrl+Z / Ctrl+Y","Undo / Redo"},
            {"Ctrl+B",        "Build Settings (in mesh edit mode: bevel)"},
            {"Ctrl+C / Ctrl+V","Copy / paste object"},
            {"Ctrl+D",        "Duplicate selection"},
            {"Ctrl+Shift+G",  "Group selection"},
            {"Delete",        "Delete selection"},
        }},
        {"Scene view", {
            {"W / E / R",     "Move / Rotate / Scale tool"},
            {"X",             "Local / world gizmo space"},
            {"F",             "Frame (focus) the selection"},
            {"Shift+I",       "Isolate selection (Esc exits)"},
            {"Shift+Space",   "Maximize the Scene view / bring the panels back"},
            {"Ctrl+Alt+1..3", "Save camera bookmark"},
            {"Ctrl+1..3",     "Recall camera bookmark"},
            {"Arrows",        "Nudge selected UI widget (Shift = grid step)"},
            {"Ctrl+Wheel",    "Zoom UI authoring view"},
        }},
        {"Mesh edit mode", {
            {"Tab",           "Object / Edit mode"},
            {"1 / 2 / 3",     "Vertex / Edge / Face select"},
            {"G / R / S",     "Move / Rotate / Scale the selection"},
            {"G G",           "Edge slide"},
            {"Ctrl+R",        "Loop cut (scroll for more cuts)"},
            {"Ctrl+B",        "Bevel the selected edges"},
            {"K",             "Knife (Enter cuts)"},
            {"Alt+Click",     "Select an edge loop"},
            {"Ctrl+Alt+Click","Select an edge ring"},
        }},
        {"Panels & tabs", {
            {"Ctrl+Tab",      "Switch to the previous panel (hold Ctrl, Tab again to go further)"},
            {"Ctrl+Shift+Tab","Switch panels, going backwards"},
            {"Middle-click",  "Close a panel tab"},
            {"Drag a tab",    "Reorder it, dock it elsewhere, or drag it out to float"},
            {"Right-click tab","Tab menu: add a tab, close, float, layouts, side tabs"},
        }},
        {"Hierarchy", {
            {"F2",            "Rename object"},
            {"Ctrl+Click",    "Add/remove from selection"},
            {"Shift+Click",   "Range select"},
            {"Ctrl+Up/Down",  "Reorder among siblings"},
            {"Double-click",  "Frame object (in search results)"},
        }},
        {"Script Editor", {
            {"Ctrl+F",        "Find in this file"},
            {"Ctrl+Shift+F",  "Find in Files (project-wide)"},
            {"Ctrl+Click",    "Go to definition"},
            {"Ctrl+E",        "Command palette"},
            {"Ctrl+G",        "Go to line"},
            {"Ctrl+Alt+L",    "Format document"},
            {"F2",            "Next warning"},
        }},
        {"Visual Script graph", {
            {"Right-click / Space", "Add a node or an action step"},
            {"Right- / middle-drag", "Pan"},
            {"Scroll",        "Zoom"},
            {"Home / F",      "Show all / frame selection"},
            {"Ctrl+C / Ctrl+V / Ctrl+D","Copy / paste / duplicate"},
            {"Delete",        "Delete selection"},
            {"C",             "Comment around selection"},
        }},
        {"Sprite Editor", {
            {"P / E / F / I", "Pencil / Eraser / Fill / Pick tool"},
            {"Ctrl+Z",        "Undo stroke"},
        }},
    };
    return s;
}

/// The sections and rows whose keys or description contain `filter` (any case); a section with no match is left out. Empty: all.
inline std::vector<ShortcutSection> FilterShortcuts(const std::vector<ShortcutSection>& all, const char* filter) {
    auto lower = [](const char* s) { std::string r(s ? s : ""); for (char& c : r) c = (char)std::tolower((unsigned char)c); return r; };
    const std::string q = lower(filter);
    std::vector<ShortcutSection> out;
    for (const ShortcutSection& sec : all) {
        ShortcutSection kept{sec.title, {}};
        for (const ShortcutRow& r : sec.rows)
            if (q.empty() || lower(r.keys).find(q) != std::string::npos || lower(r.what).find(q) != std::string::npos) kept.rows.push_back(r);
        if (!kept.rows.empty()) out.push_back(std::move(kept));
    }
    return out;
}

struct ShortcutsState { char filter[48] = ""; };

// ============================================================================================================================
// Net (View > Panels > Net): the network simulator's switches and the last second's traffic per object
// ============================================================================================================================

struct NetTrafficRow { std::string name; float messagesPerSec = 0.0f, bytesPerSec = 0.0f; };

struct NetSimModel {
    bool* enabled = nullptr;                // the simulator's values, edited in place (null: not shown)
    float* latencyMs = nullptr;
    float* jitterMs = nullptr;
    float* loss = nullptr;                  // 0..1 (shown as a percentage)
    float* duplicate = nullptr;             // 0..1
    float wireInPerSec = 0.0f, wireOutPerSec = 0.0f;   // bytes
    std::vector<NetTrafficRow> rows;        // highest bytes/s first
};

struct NetSimIntent { bool changed = false; };   // a value changed (already written through its pointer, and kept in range)

/// The ranges the simulator accepts: no negative delay, loss and duplicate between 0 and 1. A NaN becomes the lower bound.
inline void ClampNetSim(NetSimModel& m) {
    auto clamp = [](float* v, float lo, float hi) { if (v) *v = !(*v >= lo) ? lo : (*v > hi ? hi : *v); };
    clamp(m.latencyMs, 0.0f, 1e9f); clamp(m.jitterMs, 0.0f, 1e9f);
    clamp(m.loss, 0.0f, 1.0f); clamp(m.duplicate, 0.0f, 1.0f);
}
inline std::string NetWireText(const NetSimModel& m) {
    char b[96];
    std::snprintf(b, sizeof b, "Wire  in %.1f KB/s    out %.1f KB/s", m.wireInPerSec / 1024.0f, m.wireOutPerSec / 1024.0f);
    return b;
}
inline const char* kNetSimOffNote = "off = packets go straight to the socket";
inline const char* kNetTrafficNote = "Last full second. Objects are synced ids, RPC names, or channels.";

// ============================================================================================================================
// Find in Files (Ctrl+Shift+F in the Script Editor): every project script searched for a term; a hit opens the Script Editor there
// ============================================================================================================================

struct FindHit { std::string path; int line = 0; std::string preview; };

constexpr std::size_t kFindInFilesCap = 200;   // the search stops at this many hits

struct FindInFilesModel {
    std::vector<FindHit> hits;
    bool ran = false;                       // a search has run (the status line says how many it found)
    bool focusQuery = false;                // put the keyboard in the field this frame (the window was just opened)
    std::string error;                      // a bad regex: shown in red instead of the status line
};

struct FindInFilesState {
    char query[128] = "";
    char replaceWith[128] = "";             // Replace in All Files writes this over every match (a regex can use $1, $2 and $&)
    bool matchCase = false, wholeWord = false, regex = false;   // the Script Editor's find bar has the same three
};

struct FindInFilesIntent {
    bool search = false;                    // Enter in the field, Search, or an option changed, with a term typed: the host runs the search
    bool replaceAll = false;                // Replace in All Files (only with a term and hits): the host rewrites every changed script
    int open = -1;                          // a hit was clicked (index into hits): the host opens the script at that line
};

/// Replace in All Files is offered only once a search with a term has found something.
inline bool FindInFilesCanReplace(const FindInFilesModel& m, const FindInFilesState& st) { return st.query[0] && !m.hits.empty(); }

/// The line under the field: a hint before the first search, else how many hits (and whether the cap was reached).
inline std::string FindInFilesStatus(const FindInFilesModel& m, const char* query) {
    if (!m.error.empty()) return m.error;
    if (!m.ran) return "Type a term and press Enter. Searches .okay / .lua / .cs scripts under Assets.";
    if (m.hits.empty()) return std::string("No matches for \"") + (query ? query : "") + "\".";
    char b[64];
    std::snprintf(b, sizeof b, "%d match%s%s", (int)m.hits.size(), m.hits.size() == 1 ? "" : "es",
                  m.hits.size() >= kFindInFilesCap ? " (capped at 200)" : "");
    return b;
}
/// A hit's label: the file's name (no folders) and the line, "Player.okay:12".
inline std::string FindHitLabel(const FindHit& h) {
    const std::size_t slash = h.path.find_last_of("/\\");
    return (slash == std::string::npos ? h.path : h.path.substr(slash + 1)) + ":" + std::to_string(h.line);
}
/// A hit's preview, at most 120 bytes (the line as it was found, leading blanks dropped by the search).
inline std::string FindHitPreview(const FindHit& h) { return h.preview.size() > 120 ? h.preview.substr(0, 120) : h.preview; }

// ============================================================================================================================
// Data Asset: a .okaydata file's key / value fields (the Scriptable Object editor)
// ============================================================================================================================

struct DataAssetModel {
    std::string path;
    std::vector<std::pair<std::string, std::string>>* fields = nullptr;   // edited in place (the keys and values)
};

struct DataAssetIntent {
    bool changed = false;                   // a key or value was typed in (already written)
    int remove = -1;                        // X on a row: the host erases that field
    bool add = false;                       // Add Field
    bool save = false;                      // Save
};

inline const char* kDataAssetScriptNote = "Read from script: data_num(\"file.okaydata\", \"key\") / data_str(...)";
constexpr std::size_t kDataKeySize = 64, kDataValueSize = 192;   // the longest key and value the fields take (bytes, with the end)

// ============================================================================================================================
// Plugin Manager (Plugins > Plugin Manager): the editor plugins found, each with its switch, scope and Edit / Open buttons
// ============================================================================================================================

struct PluginRow {
    std::string name, description, error;  // the error (red) is shown instead of the description
    bool enabled = false;
    bool user = false;                      // in the editor's plugins/ folder (all projects), else this project's EditorPlugins/
    bool hasWindow = false;                 // the plugin draws a window (Open / Close shown)
    bool windowOpen = false;
};

struct PluginManagerModel { std::vector<PluginRow> rows; };

struct PluginManagerIntent {
    bool newPlugin = false, reloadAll = false, openFolder = false;   // the three buttons at the top
    int toggle = -1;                        // a row's switch was clicked: the host turns that plugin to !enabled
    int edit = -1;                          // Edit: the host opens the plugin's script
    int openClose = -1;                     // Open / Close: the host shows or hides the plugin's window
};

inline const char* kPluginManagerNote = "Plugins are OkayScript files in EditorPlugins/ (this project) or the editor's plugins/ folder "
                                        "(all projects). Saving a plugin reloads it. See docs/editor/editor-plugins.md.";
inline const char* kPluginManagerEmpty = "No plugins found. Click + New Plugin to start one.";
inline const char* PluginScopeText(const PluginRow& r) { return r.user ? "All projects" : "This project"; }

// ============================================================================================================================
// Map Humanoid Bones: the 15 body bones picked by hand for a rig whose bone names say nothing ("Bone.001"); the shared mapper's
// shape checks run live, so a wrong pick (a leg under an arm, sides swapped) says why
// ============================================================================================================================

constexpr int kBoneSlotCount = 15;   // okay::humanoid::BoneCount, in its order
inline const char* const kBoneSlotNames[kBoneSlotCount] = {"Hips", "Spine / chest", "Head",
    "Left upper arm", "Left forearm", "Left hand", "Right upper arm", "Right forearm", "Right hand",
    "Left thigh", "Left shin", "Left foot", "Right thigh", "Right shin", "Right foot"};

struct BoneMapModel {
    bool hasModel = false;                  // false: only the "Select an imported model" line
    std::string modelName;
    std::vector<std::string> bones;         // the model's bones (every object under it with a transform), in scene order
    std::string autoName[kBoneSlotCount];   // the bone the name rules found per slot ("none")
    std::string* picks = nullptr;           // kBoneSlotCount picks, edited in place: "" Auto, "-" None, else a bone's name
    bool humanoid = false;                  // the mapper's verdict on the picks
    int found = 0;
    std::string why;                        // why it is not a humanoid yet
    bool forRetarget = false;               // opened from a Humanoid Retarget: "Apply to Humanoid Retarget", else "Use Built-in Animations"
};

struct BoneMapIntent {
    bool changed = false;                   // a pick changed (already written), or Clear set them all to Auto
    bool apply = false;                     // the action button (only while the picks make a humanoid)
};

inline const char* kBoneMapNoModel = "Select an imported model and choose Map Humanoid Bones.";
inline const char* kBoneMapNote = "Pick each body bone. Auto keeps the bone found by its name.";
/// What a slot's list shows closed: "Auto (<found>)", "None", or the bone picked.
inline std::string BonePickText(const std::string& pick, const std::string& autoName) {
    if (pick.empty()) return "Auto (" + autoName + ")";
    return pick == "-" ? std::string("None") : pick;
}
inline std::string BoneMapStatus(const BoneMapModel& m) {
    return m.humanoid ? "Humanoid: " + std::to_string(m.found) + "/15 bones mapped" : "Not a humanoid yet: " + m.why;
}

// ============================================================================================================================
// Save Manager: the .okaysave files of a project and their keys (type:payload), viewed, edited, added, removed or wiped
// ============================================================================================================================

struct SaveKeyRow { std::string key; char type = 's'; std::string payload; };

constexpr int kSaveTypeCount = 5;
inline const char kSaveTypeCodes[kSaveTypeCount] = {'f', 'i', 'b', 's', 'v'};
inline const char* const kSaveTypeNames[kSaveTypeCount] = {"float", "int", "bool", "string", "Vector3"};
inline const char* SaveTypeName(char t) {
    for (int i = 0; i < kSaveTypeCount; ++i) if (kSaveTypeCodes[i] == t) return kSaveTypeNames[i];
    return "string";
}
/// A stored value: the type's letter, a colon, the payload.
inline std::string SaveRawValue(char type, const std::string& payload) { return std::string(1, type) + ":" + payload; }
/// The file's keys as rows, sorted by key (an empty value is a string; a value shorter than "t:" has no payload).
template <class Map>
std::vector<SaveKeyRow> SaveKeyRows(const Map& raw) {
    std::vector<SaveKeyRow> rows;
    rows.reserve(raw.size());
    for (const auto& kv : raw) rows.push_back({kv.first, kv.second.empty() ? 's' : kv.second[0], kv.second.size() > 2 ? kv.second.substr(2) : std::string()});
    std::sort(rows.begin(), rows.end(), [](const SaveKeyRow& a, const SaveKeyRow& b) { return a.key < b.key; });
    return rows;
}
/// The key filter: any case, part of the key. Empty: every key.
inline bool SaveKeyMatches(const std::string& key, const char* filter) {
    if (!filter || !filter[0]) return true;
    std::string k = key, f = filter;
    for (char& c : k) c = (char)std::tolower((unsigned char)c);
    for (char& c : f) c = (char)std::tolower((unsigned char)c);
    return k.find(f) != std::string::npos;
}

struct SaveManagerModel {
    std::vector<std::string> files;         // the default save file, then every .okaysave in the project
    std::string selected;                   // "" : none chosen yet
    std::vector<SaveKeyRow> rows;           // the selected file's keys (SaveKeyRows)
    bool dirty = false;                     // edits not written to disk yet
};

struct SaveManagerState {
    char filter[64] = "";
    char newKey[64] = "";
    int newType = 0;                        // index into kSaveTypeCodes
    char newValue[128] = "0";
};

struct SaveManagerIntent {
    int choose = -1;                        // a file was picked from the list (index into files)
    bool reload = false;
    int edit = -1;                          // a value was typed in (index into rows): set rows[edit].key to editRaw
    std::string editRaw;
    int remove = -1;                        // X on a row (index into rows)
    bool add = false;                       // Add with a key typed: set addKey to addRaw (the fields are emptied here)
    std::string addKey, addRaw;
    bool save = false;                      // Save to disk
    bool clearAll = false;                  // Clear in the "Clear save keys?" box
};

inline const char* kSaveManagerNote = "Runtime save files (Easy-Save-style key/value data)";
inline const char* kSaveManagerNoFile = "No file selected.";
inline const char* kSaveClearNote = "Nothing is written to disk until you press Save to disk.";

// ============================================================================================================================
// Material: a .okaymat asset's surface look, its preview ball, Save and Apply to Selection
// ============================================================================================================================

struct MaterialModel {
    std::string path;
    float color[4] = {1, 1, 1, 1};          // the values, edited in place (the host copies them back on intent.changed)
    float emissive[3] = {0, 0, 0};
    float specular = 0.0f, shininess = 32.0f;
    bool unlit = false, doubleSided = false;
    std::string texture;
    float tiling[2] = {1, 1};
    bool canApply = false;                  // a mesh is selected
};

struct MaterialIntent {
    bool changed = false;
    bool browse = false;                    // "..." next to the texture: the host opens its file dialog
    bool save = false, apply = false;
};

/// The preview ball's colour: the albedo brightened by the emissive (at 60%), each channel at most 1.
inline void MaterialPreviewColor(const MaterialModel& m, float out[3]) {
    for (int i = 0; i < 3; ++i) out[i] = std::min(1.0f, m.color[i] + m.emissive[i] * 0.6f);
}
/// Where a material ball goes in a rectangle: the ball, the soft light spot at its upper left, and the specular glint (the Project
/// panel's tiles draw the first two, the Material window all three).
struct MaterialBall { float cx = 0, cy = 0, r = 0, spotX = 0, spotY = 0, spotR = 0, glintX = 0, glintY = 0, glintR = 0; };
inline MaterialBall MaterialBallIn(float x0, float y0, float x1, float y1) {
    MaterialBall b;
    b.cx = (x0 + x1) * 0.5f; b.cy = (y0 + y1) * 0.5f;
    b.r = std::min(x1 - x0, y1 - y0) * 0.32f;
    b.spotX = b.cx - b.r * 0.35f; b.spotY = b.cy - b.r * 0.38f; b.spotR = b.r * 0.28f;
    b.glintX = b.cx - b.r * 0.30f; b.glintY = b.cy - b.r * 0.34f; b.glintR = b.r * 0.12f;
    return b;
}
inline const char* kMaterialApplyNote = "(select a mesh to apply)";

// ============================================================================================================================
// Frame time (View > Rendering > Frame-time overlay): FPS and frame time over the last frames, a graph, and where the newest
// frames went (the editor's okay::editor::perf numbers), in a small window that sizes itself
// ============================================================================================================================

struct PerfSection { std::string name; double ms = 0.0; float share = 0.0f; };

struct PerfOverlayModel {
    double fps = 0.0, avgMs = 0.0, p95Ms = 0.0, worstMs = 0.0, lowFps = 0.0;   // over the last 120 frames
    double workMs = 0.0, sleepMs = 0.0;     // the newest frames' average without and of the limiter's sleep
    bool collecting = false;                // the profiler is off or has fewer than two frames
    std::vector<float> plot;                // frame times (ms), oldest first
    int breakFrames = 0;                    // how many frames the sections are averaged over
    std::vector<PerfSection> sections;      // biggest first (PerfSections)
    std::string renderer;
    int sceneW = 0, sceneH = 0;
    float scale = 1.0f;
    bool perfMode = false;
};

struct PerfOverlayIntent { bool copyReport = false, openProfiler = false; };

/// The FPS colour: green from 100, amber from 60, red below.
inline void PerfFpsColor(double fps, float rgb[3]) {
    if (fps >= 100.0)     { rgb[0] = 0.45f; rgb[1] = 0.85f; rgb[2] = 0.55f; }
    else if (fps >= 60.0) { rgb[0] = 0.95f; rgb[1] = 0.80f; rgb[2] = 0.35f; }
    else                  { rgb[0] = 0.95f; rgb[1] = 0.45f; rgb[2] = 0.40f; }
}
inline std::string PerfTimesText(const PerfOverlayModel& m) {
    char b[128];
    std::snprintf(b, sizeof b, "%.2f ms avg   95%%: %.2f   worst: %.2f   1%% low: %.0f FPS", m.avgMs, m.p95Ms, m.worstMs, m.lowFps);
    return b;
}
/// "Without the limiter's sleep ..." when the limiter slept a noticeable part of the frame; empty otherwise.
inline std::string PerfSleepText(const PerfOverlayModel& m) {
    if (!(m.sleepMs > 0.05 && m.workMs > 0.0)) return std::string();
    char b[96];
    std::snprintf(b, sizeof b, "Without the limiter's sleep: %.2f ms = %.0f FPS possible", m.workMs, 1000.0 / m.workMs);
    return b;
}
/// The graph's top (at least a 60 FPS frame, else 10% over the worst) and its caption.
inline float PerfPlotTop(const PerfOverlayModel& m) { return (float)std::max(16.7, m.worstMs * 1.1); }
inline std::string PerfPlotCaption(const PerfOverlayModel& m) {
    char b[48];
    std::snprintf(b, sizeof b, "last %d frames, top %.0f ms", (int)m.plot.size(), (double)PerfPlotTop(m));
    return b;
}
inline std::string PerfSectionBar(const PerfSection& s) {
    char b[40];
    std::snprintf(b, sizeof b, "%.2f ms  %.0f%%", s.ms, (double)s.share * 100.0);
    return b;
}
inline std::string PerfViewText(const PerfOverlayModel& m) {
    char b[96];
    std::snprintf(b, sizeof b, "Scene view %dx%d, scale %.2f%s", m.sceneW, m.sceneH, (double)m.scale, m.perfMode ? ", performance mode" : "");
    return b;
}
/// The sections biggest first, the ones under 0.005 ms left out (except `keep`, the Scene view, which is always listed); each
/// with its share of `total`.
inline std::vector<PerfSection> PerfSections(const std::vector<std::string>& names, const std::vector<double>& ms, double total, int keep) {
    std::vector<int> order;
    for (int k = 0; k < (int)ms.size() && k < (int)names.size(); ++k) order.push_back(k);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return ms[(std::size_t)a] > ms[(std::size_t)b]; });
    std::vector<PerfSection> out;
    for (int k : order) {
        if (ms[(std::size_t)k] < 0.005 && k != keep) continue;
        out.push_back({names[(std::size_t)k], ms[(std::size_t)k], total > 0.0 ? (float)(ms[(std::size_t)k] / total) : 0.0f});
    }
    return out;
}

// ============================================================================================================================
// Input (View > Panels > Input): what the engine sees right now (keys, mouse, controllers, actions), the last events, record
// and replay, and each action's response curve
// ============================================================================================================================

struct InputResponse { float deadzone = 0.0f, curve = 1.0f, sensitivity = 1.0f; bool invertX = false, invertY = false; };

struct InputPanelModel {
    bool playing = false;
    std::vector<std::string> snapshot;      // "Right now"
    std::vector<std::string> controllers;   // which controller is plugged in
    struct Player { int number = 1; std::vector<std::string> lines; };
    std::vector<Player> players;            // each local player's number and action lines
    std::vector<std::string> events;        // the last events, newest first
    std::string recordStatus;               // "Kept: 12 frames"
    std::vector<std::string> actions;       // the actions' names (the Response curves list)
    bool direction = false;                 // the chosen action is 2D (Invert X / Y shown)
    float value = 0.0f;                     // the chosen action's value now
    InputResponse response;                 // the chosen action's response, edited in place
    std::function<float(float, const InputResponse&)> shape;   // the curve: how far pushed (0..1) to what the game gets
};

struct InputPanelState {
    int action = 0;                         // the chosen action (index into actions)
};

struct InputPanelIntent {
    bool clearEvents = false;
    bool record = false, stop = false, replay = false, copyText = false;
    bool responseChanged = false;           // a slider or box moved (model.response holds the new values)
    bool resetCurve = false;
};

inline const char* kInputNotPlaying = "Press Play, then click the Game view: the game only receives input while it plays.";
inline const char* kInputNoPlayer = "No local player yet (ia_join or the first ia_ read creates one).";
inline const char* kInputRecordNote = "Record what you press while the game plays, then replay it to reproduce a bug. While it replays, "
                                      "the keyboard and mouse are ignored.";
inline const char* kInputCurveCaption = "how far you push (left to right) -> what the game gets";

// ============================================================================================================================
// Timers (View > Panels > Timers): the scene scheduler's tasks, then the tweens, as the engine dumps them
// ============================================================================================================================

/// The text split into its lines (a trailing newline makes no empty last line; "\r" before a newline is dropped).
inline std::vector<std::string> TextLines(const std::string& text) {
    std::vector<std::string> out;
    std::size_t a = 0;
    while (a < text.size()) {
        std::size_t e = text.find('\n', a);
        if (e == std::string::npos) e = text.size();
        std::size_t end = e;
        if (end > a && text[end - 1] == '\r') --end;
        out.push_back(text.substr(a, end - a));
        a = e + 1;
    }
    return out;
}

// ============================================================================================================================
// Input Actions (View > Editors & Tools > Input Actions): an input asset (.okayinput) - control schemes, action maps, actions
// with their bindings, processors and interactions - with a validation list and a live view of the players' actions
// ============================================================================================================================

constexpr std::size_t kIaFileSize = 512, kIaNameSize = 64, kIaPartSize = 160, kIaInteractionSize = 96;

struct InputActionRow { std::string name, type; };          // an action of a map and its value type ("button", "vector2" ...)
struct InputActionMapRow {
    std::string name;
    int priority = 0;
    bool consume = false, enabled = true;
    std::vector<InputActionRow> actions;
};
struct InputBindingRow { std::vector<std::string> parts; std::string processors; };   // one input per part ("key:w"); processors as text

struct InputActionsModel {
    bool dirty = false;                     // the asset has changes that are not saved
    std::vector<std::string> schemes;       // "Keyboard+Mouse keyboard mouse"
    std::vector<InputActionMapRow> maps;
    // the Action tab (the selected action; hasAction false: none or it is gone)
    bool hasAction = false;
    std::vector<std::string> describe;      // what the action is and does, a line each
    std::vector<InputBindingRow> bindings;
    std::vector<std::string> interactions;  // "hold(0.5)"
    // the Check tab
    std::vector<std::string> problems;
    // the Live tab
    std::vector<std::string> controllers;
    struct Player { int number = 1; std::vector<std::string> lines; };
    std::vector<Player> players;
};

struct InputActionsState {
    char file[kIaFileSize] = "";            // the asset's path: Load and Save use it
    char name[kIaNameSize] = "";            // the name field (+ Map, + Scheme, + Action)
    char interaction[kIaInteractionSize] = "";   // the "add interaction" field
    int newType = 0;                        // + Action's value type (index into kIaNewTypes)
    std::string selected;                   // the action shown in the Action tab
    std::string status;                     // the last answer ("Saved.", "Map name taken ...")
    int forceTab = -1;                      // 0 Action, 1 Check, 2 Live: chosen on the next frame (-1 leaves it)
    // the binding fields' text while they are edited: parts of every binding one after the other, then one processors field each
    std::vector<std::vector<char>> partBufs, procBufs;
};

struct InputActionsIntent {
    bool load = false, save = false, newDefault = false, migrate = false, useInGame = false;
    bool addMap = false, addScheme = false, addAction = false, deleteAction = false;
    bool select = false; std::string selectName;            // an action row was clicked
    int partBinding = -1, partIndex = -1; std::string partText;   // Enter in a binding's input field
    int procBinding = -1; std::string procText;                    // Enter in a binding's processors field
    int removeBinding = -1;
    int addBinding = -1;                                           // index into kIaBindingKinds
    bool addInteraction = false; std::string interactionText;      // Enter in the interaction field
    int removeInteraction = -1;
};

inline const char* const kIaNewTypes[] = {"button", "axis", "vector2", "vector3"};
inline const char* const kIaBindingKinds[] = {"+ single", "+ 2D vector", "+ 3D vector", "+ 1D axis", "+ chord"};
inline const char* kIaPickAction = "Pick an action on the left.";
inline const char* kIaNoProblems = "No problems found.";
inline const char* kIaNoPlayer = "No local player yet: a script that reads an action (ia_x, ia_down ...) joins one, or call ia_join().";
inline const char* kIaInteractionHint = "add interaction (Enter): hold(0.5)  tap(0.2)  multitap(2)  repeat(0.1)  press  release";

/// A map's title line: "Gameplay  (priority 0, consumes, off)".
inline std::string InputMapTitle(const InputActionMapRow& m) {
    return m.name + "  (priority " + std::to_string(m.priority) + (m.consume ? ", consumes" : "") + (m.enabled ? "" : ", off") + ")";
}
/// An action's row in the list: "    Jump  [button]".
inline std::string InputActionLabel(const InputActionRow& a) { return "    " + a.name + "  [" + a.type + "]"; }
/// The first part field of each binding in InputActionsState::partBufs (the parts of every binding one after the other).
inline std::vector<std::size_t> InputPartOffsets(const InputActionsModel& m) {
    std::vector<std::size_t> off;
    std::size_t n = 0;
    for (const InputBindingRow& b : m.bindings) { off.push_back(n); n += b.parts.size(); }
    off.push_back(n);
    return off;
}

} // namespace okaypanels

// The Hierarchy panel (its own header, std only as well).
#include "HierarchyPanelModel.hpp"
#include "InspectorPanelModel.hpp"
