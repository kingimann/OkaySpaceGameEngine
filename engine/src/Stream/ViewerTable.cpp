// OkayLive per-viewer table (okay/Stream/ViewerTable.hpp). Written for this engine from docs/engine/okaylive_plan.md 4.4.
// Memory only: nothing here reads or writes a file.
#include "okay/Stream/ViewerTable.hpp"
#include <algorithm>

namespace okay::stream {

std::string ViewerTable::KeyOf(Platform p, const std::string& userId) {
    return std::string(PlatformName(p)) + ":" + userId;
}

ViewerEntry ViewerTable::TakeOut(const std::string& key) {
    auto it = m_byKey.find(key);
    ViewerEntry e = std::move(it->second);
    m_byKey.erase(it);
    m_keyOfHandle.erase(e.handle);
    m_byIdle.erase({e.lastSeen, e.handle});
    return e;
}

ViewerEntry* ViewerTable::Touch(Platform p, const Viewer& v, const std::string& safeName, double now, bool& joined,
                                std::vector<ViewerEntry>* evicted) {
    joined = false;
    if (maxViewers == 0) return nullptr;
    // A viewer with no id (should not happen with real platforms) is told apart by name.
    const std::string key = KeyOf(p, v.userId.empty() ? "name:" + v.displayName : v.userId);
    auto it = m_byKey.find(key);
    if (it != m_byKey.end()) {
        ViewerEntry& e = it->second;
        if (now > e.lastSeen) {   // a clock that steps back does not make anyone look older
            m_byIdle.erase({e.lastSeen, e.handle});
            e.lastSeen = now;
            m_byIdle.insert({e.lastSeen, e.handle});
        }
        e.displayName = safeName;
        e.roles = v.roles;
        return &e;
    }
    while (m_byKey.size() >= maxViewers && !m_byIdle.empty()) {
        const std::string oldKey = m_keyOfHandle[m_byIdle.begin()->second];
        ViewerEntry gone = TakeOut(oldKey);
        if (evicted) evicted->push_back(std::move(gone));
    }
    ViewerEntry e;
    e.handle = m_nextHandle++;
    e.key = key;
    e.displayName = safeName;
    e.platform = p;
    e.roles = v.roles;
    e.firstSeen = e.lastSeen = now;
    m_keyOfHandle[e.handle] = key;
    m_byIdle.insert({now, e.handle});
    joined = true;
    return &(m_byKey[key] = std::move(e));
}

ViewerEntry* ViewerTable::Find(const std::string& key) {
    auto it = m_byKey.find(key);
    return it == m_byKey.end() ? nullptr : &it->second;
}
ViewerEntry* ViewerTable::FindHandle(std::uint32_t handle) {
    auto it = m_keyOfHandle.find(handle);
    return it == m_keyOfHandle.end() ? nullptr : Find(it->second);
}
const ViewerEntry* ViewerTable::FindHandle(std::uint32_t handle) const {
    return const_cast<ViewerTable*>(this)->FindHandle(handle);
}

std::vector<ViewerEntry> ViewerTable::ExpireIdle(double now, double idleTimeout) {
    std::vector<ViewerEntry> out;
    if (idleTimeout <= 0.0) return out;
    while (!m_byIdle.empty() && now - m_byIdle.begin()->first >= idleTimeout) {
        const std::string key = m_keyOfHandle[m_byIdle.begin()->second];
        out.push_back(TakeOut(key));
    }
    return out;
}

bool ViewerTable::Remove(std::uint32_t handle, ViewerEntry* removed) {
    auto it = m_keyOfHandle.find(handle);
    if (it == m_keyOfHandle.end()) return false;
    ViewerEntry e = TakeOut(std::string(it->second));
    if (removed) *removed = std::move(e);
    return true;
}

std::vector<ViewerEntry> ViewerTable::Clear() {
    std::vector<ViewerEntry> out;
    out.reserve(m_byKey.size());
    for (auto& kv : m_byKey) out.push_back(std::move(kv.second));
    std::sort(out.begin(), out.end(), [](const ViewerEntry& a, const ViewerEntry& b) { return a.handle < b.handle; });
    m_byKey.clear();
    m_keyOfHandle.clear();
    m_byIdle.clear();
    return out;
}

std::vector<std::uint32_t> ViewerTable::Handles() const {
    std::vector<std::uint32_t> out;
    out.reserve(m_keyOfHandle.size());
    for (const auto& kv : m_keyOfHandle) out.push_back(kv.first);
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace okay::stream
