// OkayConsole system services: notifications around okay::feed::Feed (Notifications.hpp). Our own code.
#include "okayconsole/system/Notifications.hpp"
#include "FileLock.hpp"   // shared/: notifications.cfg is written under the lock the launcher takes too
#include <filesystem>

namespace okay::console::sys {

std::string NotificationKey(int kind, const std::string& id) {
    switch (kind) {
        case okay::feed::Download: return "download:" + id;
        case okay::feed::Update: return "update:" + id;
        case okay::feed::FriendOnline: return "friend-online:" + id;
        case okay::feed::Achievement: return "achievement:" + id;
        case okay::feed::Friend: return "friend:" + id;
        case okay::feed::Message: return "message:" + id;
        default: return "system:" + id;
    }
}

Notifications::Notifications(std::string dataDir)
    : file_(dataDir.empty() ? std::string() : (std::filesystem::u8path(dataDir) / kNotificationsFile).u8string()),
      oldFile_(dataDir.empty() ? std::string() : (std::filesystem::u8path(dataDir) / kOldNotificationsFile).u8string()) {}

bool Notifications::Load(std::uint32_t nowTicks, long nowWall) {
    if (file_.empty()) return false;
    const bool had = Refresh(nowTicks, nowWall);
    std::error_code ec;
    const std::filesystem::path old = std::filesystem::u8path(oldFile_);
    if (std::filesystem::is_regular_file(old, ec)) {   // OkayConsole's own file from before the two shared one: folded in once
        okay::feed::Feed mine;
        mine.FromText(okayfile::ReadAll(old), nowTicks, nowWall);
        feed_.MergeFrom(mine, known_);
        Save();
        std::filesystem::remove(old, ec);
        return true;
    }
    return had;
}

bool Notifications::Refresh(std::uint32_t nowTicks, long nowWall) {
    if (file_.empty()) return false;
    ticks_ = nowTicks; wall_ = nowWall;
    const std::string text = okayfile::ReadAll(std::filesystem::u8path(file_));
    if (text == lastText_) return false;
    lastText_ = text;
    okay::feed::Feed disk;
    disk.FromText(text, nowTicks, nowWall);
    feed_.AddKeysTo(known_);
    const bool changed = feed_.MergeFrom(disk, known_);
    feed_.AddKeysTo(known_);
    return changed;
}

void Notifications::Save() {
    if (file_.empty()) return;
    feed_.AddKeysTo(known_);
    // Read, merge, write under the file's lock: the launcher writes the same notifications.cfg.
    okayfile::RewriteLocked(std::filesystem::u8path(file_), [this](std::string& text) {
        okay::feed::Feed disk;
        disk.FromText(text, ticks_, wall_);
        feed_.MergeFrom(disk, known_);
        text = feed_.ToText();
        lastText_ = text;
        return true;
    });
}

bool Notifications::Post(int kind, const std::string& id, const std::string& title, const std::string& body, int gotoPage,
                         std::uint32_t nowTicks, long nowWall) {
    const std::string key = NotificationKey(kind, id);
    ticks_ = nowTicks; wall_ = nowWall;
    const bool added = feed_.Upsert(key, title, body, kind, gotoPage, nowTicks, nowWall);
    if (added) {
        for (auto it = toasts_.begin(); it != toasts_.end(); ++it)
            if (*it == key) { toasts_.erase(it); break; }
        toasts_.push_back(key);
    }
    Save();
    return added;
}

bool Notifications::NextToast(okay::feed::Item& out) {
    while (!toasts_.empty()) {
        const std::string key = toasts_.front();
        toasts_.pop_front();
        for (const auto& n : feed_.items)
            if (n.key == key && !n.read) { out = n; return true; }   // read or cleared meanwhile: no toast
    }
    return false;
}

bool Notifications::MarkRead(const std::string& key) {
    const bool ok = feed_.MarkRead(key);
    if (ok) Save();
    return ok;
}
void Notifications::MarkAllRead() { feed_.MarkAllRead(); Save(); }
void Notifications::Clear(const std::string& key) { feed_.Clear(key); Save(); }
void Notifications::ClearAll() { feed_.ClearAll(); toasts_.clear(); Save(); }

}  // namespace okay::console::sys
