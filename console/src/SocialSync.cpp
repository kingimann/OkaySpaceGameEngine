// OkayConsole's account-server worker (SocialSync.hpp). Our own code over the engine's okay::Friends / Messages / Workshop.
#include "SocialSync.hpp"

#include "okay/Platform/Platform.hpp"   // okay::platform::TicksMs

#include <cstdlib>

namespace okay::console {
namespace {
struct Lock {
    explicit Lock(okay::thr::Mutex* m) : m_(m) { okay::thr::LockMutex(m_); }
    ~Lock() { okay::thr::UnlockMutex(m_); }
    okay::thr::Mutex* m_;
};
std::uint32_t NowMs() { return (std::uint32_t)okay::platform::TicksMs(); }
}  // namespace

SocialSync::SocialSync(std::filesystem::path cfgDir, std::string url, std::string key)
    : cfgDir_(std::move(cfgDir)), url_(std::move(url)), key_(std::move(key)), mutex_(okay::thr::CreateMutex()) {}

SocialSync::~SocialSync() {
    okay::thr::AtomicSet(&stop_, 1);
    if (thread_) okay::thr::WaitThread(thread_, nullptr);
    if (mutex_) okay::thr::DestroyMutex(mutex_);
}

void SocialSync::Start() { if (!thread_) thread_ = okay::thr::CreateThread(Main, "okayconsole-social", this); }
void SocialSync::WantThread(const std::string& key) { Lock l(mutex_); if (key != wantThread_) { wantThread_ = key; threadNow_ = true; } }
void SocialSync::RefreshSoon() { Lock l(mutex_); refresh_ = true; threadNow_ = true; }
void SocialSync::Run(Job job) { Lock l(mutex_); jobs_.push_back(std::move(job)); }

bool SocialSync::Take(SocialSnapshot& out, int revision) {
    Lock l(mutex_);
    if (state_.revision == revision) return false;
    out = state_;
    state_.said.clear();
    return true;
}

int SocialSync::Main(void* self) { static_cast<SocialSync*>(self)->Loop(); return 0; }

void SocialSync::Loop() {
    okay::account::AccountService acct(cfgDir_, url_, key_);
    std::uint32_t nextLists = 0, nextStore = 0, nextThread = 0;
    while (okay::thr::AtomicGet(&stop_) == 0) {
        std::vector<Job> jobs;
        std::string want;
        bool refresh = false, threadNow = false;
        {
            Lock l(mutex_);
            jobs.swap(jobs_);
            want = wantThread_;
            refresh = refresh_; refresh_ = false;
            threadNow = threadNow_; threadNow_ = false;
        }
        std::vector<std::string> said;
        for (Job& j : jobs) { const std::string s = j(acct); if (!s.empty()) said.push_back(s); }
        if (!jobs.empty()) { refresh = true; threadNow = true; }
        const std::uint32_t now = NowMs();
        SocialSnapshot got;
        bool lists = false, store = false, thread = false;
        if (refresh || now >= nextLists) {
            nextLists = now + 15000;
            lists = true;
            acct.SyncSessionFromDisk();   // the launcher may have signed in, refreshed the token or signed out
            got.signedIn = acct.IsLoggedIn();
            if (got.signedIn) {
                okay::Friends fr(acct);
                okay::Messages ms(acct);
                fr.Heartbeat();   // OkayConsole counts as being around (the launcher's presence words)
                got.friends = fr.List();
                got.myId = ms.MyUserId();
                got.convs = ms.Conversations();
                got.groups = ms.MyGroups();
                got.unread = ms.UnreadRows(300);
            }
        }
        if (now >= nextStore) {
            nextStore = now + 60000;
            store = true;
            okay::Workshop ws(acct);
            bool reached = false;
            got.store = ws.List(&reached);
            got.storeReached = reached;
        }
        if (!want.empty() && (threadNow || now >= nextThread)) {
            nextThread = now + 5000;
            thread = true;
            okay::Messages ms(acct);
            if (want.rfind("d:", 0) == 0) {
                for (const okay::DirectMessage& m : ms.With(want.substr(2))) {
                    ChatLine c; c.id = m.id; c.mine = m.mine; c.body = m.body; c.when = m.when; got.thread.push_back(c);
                }
            } else if (want.rfind("g:", 0) == 0) {
                for (const okay::Messages::GroupMessage& m : ms.GroupThread(std::atol(want.c_str() + 2))) {
                    ChatLine c; c.id = m.id; c.mine = m.mine; c.sender = m.senderName; c.body = m.body; c.when = m.when; got.thread.push_back(c);
                }
            }
            got.threadKey = want;
        }
        if (lists || store || thread || !said.empty()) {
            Lock l(mutex_);
            if (lists) { state_.signedIn = got.signedIn; state_.myId = got.myId; state_.friends = std::move(got.friends);
                         state_.convs = std::move(got.convs); state_.groups = std::move(got.groups); state_.unread = std::move(got.unread); }
            if (store) { if (got.storeReached || state_.store.empty()) state_.store = std::move(got.store); state_.storeReached = got.storeReached; }
            if (thread) { state_.threadKey = got.threadKey; state_.thread = std::move(got.thread); }
            for (std::string& s : said) state_.said.push_back(std::move(s));
            ++state_.revision;
        }
        for (int i = 0; i < 10 && okay::thr::AtomicGet(&stop_) == 0; ++i) {
            okay::thr::SleepMs(50);
            Lock l(mutex_);
            if (!jobs_.empty() || threadNow_ || refresh_) break;
        }
    }
}

}  // namespace okay::console
