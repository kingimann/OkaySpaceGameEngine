// OkayConsole system services: notifications around okay::feed::Feed (Notifications.hpp). Our own code.
#include "okayconsole/system/Notifications.hpp"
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
    : file_(dataDir.empty() ? std::string() : (std::filesystem::u8path(dataDir) / kNotificationsFile).u8string()) {}

bool Notifications::Load(std::uint32_t nowTicks, long nowWall) {
    return !file_.empty() && feed_.Load(file_, nowTicks, nowWall);
}

void Notifications::Save() {
    if (!file_.empty()) feed_.Save(file_);
}

bool Notifications::Post(int kind, const std::string& id, const std::string& title, const std::string& body, int gotoPage,
                         std::uint32_t nowTicks, long nowWall) {
    const std::string key = NotificationKey(kind, id);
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
