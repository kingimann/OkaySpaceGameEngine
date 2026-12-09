#pragma once
// When the Problems list (editor/ProblemsPanel.cpp, TickProjectDiagnostics) runs its checks. The scene's own checks are cheap and run
// on the editor's thread when the scene changed (at most every 0.25 s). The project-wide check reads every text asset of the
// project (okay::CollectProjectAssetDiagnostics): the owner's okay_editor_perf.log on 2026-11-25 shows it at 1.0-1.3 s, and it ran
// in the frame on every scene change (a rename, an added component). It does not depend on the scene, so it now runs on a worker:
// when the project opens, then every `refreshSeconds` and after InvalidateFiles, never twice at once; its last result is merged in.
// No ImGui here (tests/test_project_diag_runner.cpp). The worker is a WorkerCall (editor/WorkerCall.hpp, CLAUDE.md rule 21a).
#include "WorkerCall.hpp"
#include "okay/Debug/Diagnostics.hpp"
#include "okay/Debug/ProjectDiagnostics.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace okay { class Scene; }

namespace oked {

class ProjectDiagRunner {
public:
    double refreshSeconds = 20.0;   // the project-wide check again after this long
    double sceneThrottle = 0.25;    // the scene's checks at most this often

    ProjectDiagRunner() = default;
    ProjectDiagRunner(const ProjectDiagRunner&) = delete;
    ProjectDiagRunner& operator=(const ProjectDiagRunner&) = delete;

    /// Every frame (edit mode). `sceneHash` changes when the scene does; `root` is the project folder ("" = none); `now` seconds
    /// on a steady clock. True when Items() changed (the caller hands them to EditorDiagnostics).
    bool Tick(const okay::Scene& scene, std::uint64_t sceneHash, const std::string& root, double now);
    /// The same, with the hash worked out by `sceneHash` only when it can matter: on the first tick and then at most every
    /// `sceneThrottle` seconds (SceneHash walks every object and component: about 450 objects each frame on a built map).
    bool Tick(const okay::Scene& scene, const std::function<std::uint64_t()>& sceneHash, const std::string& root, double now);
    /// What the scene's checks depend on: every object's id, name, active flag and component kinds, and the paths and
    /// sources the checks read (sprite texture, mesh, scripts, follow target, main camera, state count, nav mesh).
    static std::uint64_t SceneHash(const okay::Scene& scene);
    int SceneHashesWorkedOut() const { return m_hashes; }
    const std::vector<okay::Diagnostic>& Items() const { return m_items; }
    /// Files changed on disk (a save, an import): the project-wide check runs again soon.
    void InvalidateFiles() { m_filesDirty = true; }
    int AssetPassesStarted() const { return m_passes; }
    bool AssetPassRunning() const { return m_call.Busy(); }

    struct Job { okay::ProjectDiagOptions opt; std::vector<okay::Diagnostic> items; };   // one project-wide pass, owned with its worker

private:
    WorkerCall m_call;
    std::shared_ptr<Job> m_job;
    std::vector<okay::Diagnostic> m_sceneItems, m_assetItems, m_items;
    std::string m_root, m_assetRoot;          // the project now; the one m_assetItems is for
    std::uint64_t m_sceneHash = 0;
    double m_lastScene = -1e9, m_lastAsset = -1e9, m_lastHash = -1e9;
    bool m_haveScene = false, m_filesDirty = true;
    int m_passes = 0, m_hashes = 0;

    void StartAssetPass(double now);
    bool CollectAssetPass();                 // a finished pass taken in: true when it changed the items
};

}  // namespace oked
