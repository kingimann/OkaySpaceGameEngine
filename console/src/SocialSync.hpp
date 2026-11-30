#pragma once
// OkayConsole's link to the account server for Friends, Messages and the Store: one worker thread (shared/OkayThreads.hpp, no
// std::thread: CLAUDE.md rule 21a) that reads the friend list, the conversations and group chats, the unread rows, the open
// conversation and the Marketplace every few seconds, and runs what the person asked for (send a message, accept a request,
// ...). It talks through the engine's own okay::Friends, okay::Messages and okay::Workshop over an okay::account::AccountService
// made from the launcher's saved session (the same account and token: no second sign-in), as the launcher's pollers do. The
// UI thread takes a copy when something changed. No UI here.
#include "Pages.hpp"
#include "OkayThreads.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Messages.hpp"
#include "okay/Platform/Workshop.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace okay::console {

struct SocialSnapshot {
    bool signedIn = false;
    std::string myId;
    std::vector<okay::Friend> friends;
    std::vector<okay::Messages::ConversationPreview> convs;
    std::vector<okay::Messages::GroupConvo> groups;
    std::vector<okay::chat::UnreadRow> unread;
    std::vector<okay::WorkshopItem> store;
    bool storeReached = false;
    std::string threadKey;           ///< the conversation `thread` is for
    std::vector<ChatLine> thread;
    std::vector<std::string> said;   ///< what the finished jobs said (toasts), oldest first
    int revision = 0;
};

class SocialSync {
public:
    using Job = std::function<std::string(okay::account::AccountService&)>;   ///< returns words for a toast ("" = none)
    SocialSync(std::filesystem::path cfgDir, std::string url, std::string key);
    ~SocialSync();
    SocialSync(const SocialSync&) = delete;
    SocialSync& operator=(const SocialSync&) = delete;
    void Start();
    /// The open conversation ("d:<uid>" / "g:<id>", "" = none): read now and every few seconds while it is open.
    void WantThread(const std::string& key);
    /// Read the lists again now (after an action).
    void RefreshSoon();
    void Run(Job job);
    /// A copy of the latest state when it changed since `revision` (the `said` list is handed over once).
    bool Take(SocialSnapshot& out, int revision);

private:
    static int Main(void* self);
    void Loop();
    std::filesystem::path cfgDir_;
    std::string url_, key_;
    okay::thr::Mutex* mutex_ = nullptr;
    okay::thr::Thread* thread_ = nullptr;
    okay::thr::AtomicInt stop_;
    SocialSnapshot state_;
    std::vector<Job> jobs_;
    std::string wantThread_;
    bool refresh_ = true, threadNow_ = false;
};

}  // namespace okay::console
