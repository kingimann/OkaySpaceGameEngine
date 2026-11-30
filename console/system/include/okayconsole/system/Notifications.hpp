#pragma once
// OkayConsole system services: the notifications behind the bell and the toasts (docs/platform/okayconsole.md "System
// services"). The list, read / unread, cleared marks and the file are the launcher's feed, okay::feed::Feed
// (shared/NotificationFeed.hpp), not a second one. This adds only what OkayConsole needs around it: its own file in its
// data folder (okayconsole_notifications.cfg, so the launcher and OkayConsole never write one file at once), the keys for
// the kinds it shows (download finished, update ready, friend online, achievement), saving after every change, and the
// queue of toasts still to show (one at a time; the UI pops the next when the last one went away). No threads (rule 21a).
// Our own code.
#include "NotificationFeed.hpp"
#include <cstdint>
#include <deque>
#include <string>

namespace okay::console::sys {

constexpr const char* kNotificationsFile = "okayconsole_notifications.cfg";

/// The key of a notification of each kind, so the same thing never shows twice ("download:<id>", "update:<version>",
/// "friend-online:<uid>", "achievement:<game>:<id>").
std::string NotificationKey(int kind, const std::string& id);

class Notifications {
public:
    /// `dataDir` "" keeps everything in memory only (tests, or no data folder).
    explicit Notifications(std::string dataDir = std::string());
    /// Read the file (once, at start). False when there is none yet.
    bool Load(std::uint32_t nowTicks, long nowWall);
    /// Post one. True when it is new (it is also queued as a toast); an update of an existing one is not toasted again.
    bool Post(int kind, const std::string& id, const std::string& title, const std::string& body, int gotoPage,
              std::uint32_t nowTicks, long nowWall);
    /// The next toast to show, if any (its key is removed from the queue). A toast whose notification is gone is skipped.
    bool NextToast(okay::feed::Item& out);
    std::size_t ToastsWaiting() const { return toasts_.size(); }
    bool MarkRead(const std::string& key);
    void MarkAllRead();
    void Clear(const std::string& key);
    void ClearAll();
    int Unread() const { return feed_.Unread(); }
    const okay::feed::Feed& Feed() const { return feed_; }
    const std::string& File() const { return file_; }

private:
    void Save();
    okay::feed::Feed feed_;
    std::string file_;
    std::deque<std::string> toasts_;
};

}  // namespace okay::console::sys
