#pragma once
// OkayInstaller stage 5: the SDK and dependency manager (docs/engine/okayinstaller_plan.md, stage 5 and section 8).
//
// A Provider detects one family of development tools on this PC and says, per copy it finds, whether it can be used:
// Found, Missing, TooOld or Incompatible, with one plain sentence about what to do and the vendor's own pages (the licence
// and where to get it). The manager NEVER downloads, redistributes or installs an SDK: "Get it" only opens the vendor's page
// in the browser, and nothing is recorded (plan section 6).
//
// The ProviderRegistry knows which families each target needs (Windows, Web, Xbox Developer Mode, Android) and checks only
// the targets the person chose. Our own design; the Provider and Sdk shapes are the seam proposed in plan section 8.
#include <memory>
#include <string>
#include <vector>

namespace okayinstall::sdk {

enum class State { Found, Missing, TooOld, Incompatible };
const char* StateName(State s);    ///< "found", "missing", "too-old", "incompatible" (JSON and sdks.json)
const char* StateWords(State s);   ///< "Found", "Missing", "Too old", "Incompatible" (people)
bool ParseState(const std::string& text, State& out);

/// One copy of one SDK (or the lack of it).
struct Sdk {
    std::string id;            ///< "windows-sdk", "msvc", "mingw-w64", "gdk", "emscripten", "android-sdk", ...
    std::string name;          ///< shown to people
    std::string version;       ///< "" when unknown or missing
    std::string path;          ///< where it is ("" when missing)
    State state = State::Missing;
    std::string note;          ///< one plain sentence: what was found, or what to do
    std::string licenceUrl;    ///< the vendor's licence page (https only)
    std::string getUrl;        ///< the vendor's official download page (https only)
    /// Not in plan section 8's first draft (pending Agree from claude/mobile-1): non-empty when another tool manages this SDK
    /// and its state is not ours to judge ("android-tools": sdks.json is missing, damaged or of a format we do not read).
    std::string managedBy;
};

class Provider {   ///< one per SDK family
public:
    virtual ~Provider() = default;
    /// Every copy found (each version, each install). An empty list is read as "missing".
    virtual std::vector<Sdk> Detect() const = 0;
};

// ---- targets: what the person develops for ----
enum Target : unsigned { kWindows = 1u, kWeb = 2u, kXbox = 4u, kAndroid = 8u };
constexpr unsigned kAllTargets = kWindows | kWeb | kXbox | kAndroid;
const std::vector<unsigned>& AllTargetList();   ///< in display order
const char* TargetName(unsigned t);    ///< "windows", "web", "xbox", "android"
const char* TargetTitle(unsigned t);   ///< "Windows", "Web", "Xbox (Developer Mode)", "Android"
/// "windows,web", "all"; names in any case. False with a reason (unknown name, empty).
bool ParseTargets(const std::string& list, unsigned& out, std::string& err);
std::string TargetsText(unsigned targets);   ///< "windows,web"

// ---- the minimum versions: ONE table (docs/engine/okayinstaller_app.md section 11 lists the same, with sources) ----
struct Minimum {
    const char* family;    ///< the Sdk id
    const char* version;   ///< dotted; "" = no minimum (any version is accepted)
    const char* source;    ///< where the number comes from
};
const std::vector<Minimum>& MinimumTable();
std::string MinimumOf(const std::string& family);   ///< "" when none
/// Numeric dotted compare ("10.0.19041.0" vs "10.0.17763"): <0, 0, >0. Missing parts count as 0. A text that is not
/// dotted numbers compares by its leading number part only ("13-win32" reads as 13).
int CompareVersions(const std::string& a, const std::string& b);
/// The dotted number at the start of `text` ("13-win32" -> "13", "\"3.1.56\"\n" -> "3.1.56"), or "".
std::string LeadingVersion(const std::string& text);

// ---- the registry of providers ----
struct Use {
    unsigned target = 0;
    bool required = false;   ///< the target cannot be used without it (else: optional, shown for information)
    std::string why;         ///< one plain sentence: what it is for, for this target
};

/// One row of the result: one SDK id for one target, with every copy found.
struct Row {
    std::string id, name;
    bool required = false;
    std::string why;
    Sdk best;                 ///< the copy that counts (Found before TooOld before Incompatible before Missing; newest first)
    std::vector<Sdk> copies;  ///< everything the provider found for this id
    std::string todo;         ///< what to do, in one or two plain sentences ("" when nothing)
};
struct TargetResult {
    unsigned target = 0;
    bool ready = false;       ///< every required row is Found
    bool managed = false;     ///< another tool manages this target's SDKs (Android, until the seam is agreed)
    std::string summary;      ///< "Ready.", "2 things to do.", "Managed by the Android tools."
    std::vector<Row> rows;
};
struct Report {
    unsigned targets = 0;
    std::vector<TargetResult> perTarget;   ///< only the chosen targets, in display order
};

class ProviderRegistry {
public:
    struct Entry {
        std::string family;   ///< the provider's main id (for the minimum table and the missing row)
        std::string name;
        std::unique_ptr<Provider> provider;
        std::vector<Use> uses;
    };
    void Add(const std::string& family, const std::string& name, std::unique_ptr<Provider> provider, std::vector<Use> uses);
    const std::vector<Entry>& entries() const { return entries_; }
    /// Run the providers the chosen targets use (each once) and build the report.
    Report Check(unsigned targets) const;

private:
    std::vector<Entry> entries_;
};

/// The best copy of a list (see Row::best); a Missing Sdk with `id` and `name` when the list is empty.
Sdk BestOf(const std::vector<Sdk>& copies, const std::string& id, const std::string& name);

// ---- output ----
/// Plain text for --sdks: a beginner summary per target; `details` adds every copy with its version and folder.
std::string ReportText(const Report& r, bool details);
/// JSON for --sdks --json: {"format":"okayinstaller-sdks-report","version":1,"targets":[...]} (documented in okayinstaller_app.md section 11).
std::string ReportJson(const Report& r);

// ---- the person's choice of targets: <user data>/OkayInstaller/dev_targets.json ----
/// The default when nothing was saved: Windows only.
constexpr unsigned kDefaultTargets = kWindows;
/// {"format":"okayinstaller-dev-targets","version":1,"targets":["windows","web"]}. False when missing or damaged.
bool ParseTargetsFile(const std::string& text, unsigned& out);
std::string WriteTargetsFile(unsigned targets);

/// "Get it" opens only https:// addresses with a host (never file:, javascript: or a program).
bool IsOpenableUrl(const std::string& url);

}  // namespace okayinstall::sdk
