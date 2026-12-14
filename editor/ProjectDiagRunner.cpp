// editor/ProjectDiagRunner.hpp. Written from the plain idea of a background job whose last result is kept; nothing copied.
#include "ProjectDiagRunner.hpp"

#include "okay/Scene/Scene.hpp"
#include "okay/Testing/ObjectPath.hpp"   // testing::ComponentTypeName
#include <Okay.hpp>                       // the component kinds SceneHash reads

#include <utility>

namespace oked {

void ProjectDiagRunner::StartAssetPass(double now) {
    m_lastAsset = now;
    m_filesDirty = false;
    ++m_passes;
    if (m_root.empty()) { m_assetItems.clear(); m_assetRoot.clear(); return; }
    auto j = std::make_shared<Job>();
    j->opt.assetRoot = m_root;
    m_job = j;
    m_call.Start([j] { j->items = okay::CollectProjectAssetDiagnostics(j->opt); }, "okay-project-diag");   // no thread: runs here
}

bool ProjectDiagRunner::CollectAssetPass() {
    if (!m_call.Collect()) return false;
    std::shared_ptr<Job> j = std::move(m_job);
    const bool forNow = j && j->opt.assetRoot == m_root;   // a pass for a project that is no longer open is dropped
    if (forNow) { m_assetItems = std::move(j->items); m_assetRoot = m_root; }
    return forNow;
}

bool ProjectDiagRunner::Tick(const okay::Scene& scene, std::uint64_t sceneHash, const std::string& root, double now) {
    return Tick(scene, [sceneHash] { return sceneHash; }, root, now);
}

bool ProjectDiagRunner::Tick(const okay::Scene& scene, const std::function<std::uint64_t()>& sceneHash, const std::string& root,
                             double now) {
    bool changed = false;
    if (root != m_root) {   // another project: its own project-wide check, the old one's results go
        m_call.Drop();   // the old project's pass finishes on its own; its result is not taken
        m_job.reset();
        m_root = root;
        m_assetItems.clear();
        m_assetRoot.clear();
        m_filesDirty = true;
        changed = true;
    }
    if (CollectAssetPass()) changed = true;
    if (!m_call.Busy() && (m_filesDirty || now - m_lastAsset >= refreshSeconds)) StartAssetPass(now);
    // The hash is worked out at most every sceneThrottle seconds (the scene's checks ran no more often than that already), so a
    // change is still noticed within that time, and the walk over every object no longer runs in every frame.
    std::uint64_t hash = m_sceneHash;
    if (!m_haveScene || now - m_lastHash >= sceneThrottle) { hash = sceneHash(); m_lastHash = now; ++m_hashes; }
    if (!m_haveScene || (hash != m_sceneHash && now - m_lastScene >= sceneThrottle)) {
        okay::ProjectDiagOptions opt;
        opt.assetRoot = m_root;
        opt.checkAssetIndex = false;   // the project-wide part runs on the worker above
        m_sceneItems = okay::CollectProjectDiagnostics(scene, opt).items;
        m_sceneHash = hash;
        m_lastScene = now;
        m_haveScene = true;
        changed = true;
    }
    if (changed) {
        m_items = m_sceneItems;
        okay::MergeProjectAssetDiagnostics(m_items, m_assetItems);
    }
    return changed;
}

namespace {
std::uint64_t Mix(std::uint64_t h, const std::string& s) {
    for (unsigned char c : s) h = h * 131u + c;
    return h;
}
}  // namespace

std::uint64_t ProjectDiagRunner::SceneHash(const okay::Scene& scene) {
    using namespace okay;
    std::uint64_t h = scene.StructureVersion() * 0x9E3779B185EBCA87ull ^ (scene.ComponentVersion() << 1);
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        h = Mix(h, up->Guid());
        h = Mix(h, up->name);
        h = h * 131u + (up->active ? 1u : 0u);
        for (const auto& c : up->Components()) {
            if (!c) continue;
            h = Mix(h, testing::ComponentTypeName(*c));
            if (auto* sr = dynamic_cast<SpriteRenderer*>(c.get())) h = Mix(h, sr->texture);
            if (auto* mr = dynamic_cast<MeshRenderer*>(c.get())) h = Mix(h, mr->meshPath);
            if (auto* sc = dynamic_cast<ScriptComponent*>(c.get())) {
                h = Mix(h, sc->Path());
                h = h * 131u + (std::uint64_t)sc->Source().size();
                if (!sc->Source().empty()) h = Mix(h, sc->Source().substr(0, 48));
            }
            if (auto* vs = dynamic_cast<VisualScriptComponent*>(c.get())) {
                h = Mix(h, vs->Path());
                h = h * 131u + (std::uint64_t)vs->Source().size();
                if (!vs->Source().empty()) h = Mix(h, vs->Source().substr(0, 48));
            }
            if (auto* ft = dynamic_cast<FollowTarget2D*>(c.get())) h = Mix(h, ft->target);
            if (auto* cam = dynamic_cast<Camera*>(c.get())) h = h * 131u + (cam->main ? 3u : 1u);
            if (auto* sm = dynamic_cast<AnimStateMachine*>(c.get())) h = h * 131u + (std::uint64_t)sm->states.size();
            if (auto* nav = dynamic_cast<NavMeshSurface*>(c.get())) h = Mix(h, nav->navPath);
        }
    }
    return h;
}

}  // namespace oked
