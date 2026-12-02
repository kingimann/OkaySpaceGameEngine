#pragma once
// Engine C interface: what an okay_account holds (okay/CApi/okay.h okay_account_*), shared by Account.cpp (sign-in, the
// profile, friends, invites, notifications, deleting the account) and Social.cpp (messages, forums, game servers, reports and
// blocks). Moved here from Account.cpp so both files read one account; our own code.
#include "CApiInternal.hpp"

#include "NotificationFeed.hpp"   // shared/: the bell's feed
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Forums.hpp"
#include "okay/Platform/Profiles.hpp"   // Profile.cpp: public profiles
#include "okay/Net/ServerQuery.hpp"      // pinging the game servers without blocking (Servers.cpp)

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace okay::capi {

struct FriendRow { std::string id, name, username, line; long long row = 0; int pending = 0, incoming = 0, online = 0; };
struct InviteRow { long long id = 0; std::string text, sub; int canAccept = 0; };

/// A conversation in the Messages list: a direct chat ("d:<their account id>") or a group ("g:<group id>").
struct ChatRow {
    std::string key, title, line, peer, owner;
    long long when = 0, lastId = 0, groupId = 0;
    int unread = 0, group = 0, members = 0, online = 0;
    int pinned = 0, muted = 0, markedUnread = 0, archived = 0;   // this device's marks (chat_flags_<account>.cfg)
    int mine = 0;                                                // I own the group
};
/// One message of the open conversation.
struct MessageRow {
    long long id = 0, when = 0, replyTo = 0;
    std::string sender, senderId, body, raw, inviteFrom;   // raw: the words as sent (body may be "Party invite")
    std::string replySender, replyBody;                    // the quoted message, when it is among the ones read
    std::string reactions, myReactions;                    // "heart:2,laugh:1" and "heart,laugh"
    std::string mediaUrl, mediaPath, fileName, fileSize;   // a picture or a file
    int mine = 0, edited = 0, kind = 0, receipt = 0;
    int pinned = 0, starred = 0;                           // pinned in the chat (for everyone); saved on this device
};
struct MemberRow { std::string id, name; int owner = 0, me = 0; long long lastRead = 0; };
/// A message saved on this device (chat_starred_<account>.cfg).
struct StarRow { std::string key, chat, sender, body; long long id = 0, when = 0; };
/// One earlier version of an edited message (message_edits), oldest first.
struct EditRow { std::string body; long long when = 0; };
/// A forum section (0 = the general board: threads posted in no section).
struct SectionRow {
    long long id = 0, threads = 0, members = 0, latest = 0;
    std::string name, description;
    int joined = 0, banned = 0, role = 0, canModerate = 0, color = 0;
};
/// A game server from the server browser's listing (okay::Matchmaking::BrowseWith), or one saved in servers.cfg (a favourite
/// or a server played before) that is not listed now (listed = 0).
struct ServerRow {
    std::string name, game, map, region, address, link, host;
    int players = 0, maxPlayers = 0, password = 0, dedicated = 0, auth = 0;
    int listed = 1, favorite = 0;
    long long lastPlayed = 0;
    int pingMs = -1, pingState = 0;   // pingState: OKAY_PING_* (okay.h)
};

/// Cloud.cpp: a cloud project ("Get from cloud") and a shared game, as okay_cloud_project / okay_share hand them out.
struct CloudRow { std::string id, name; long long revision = 0, updated = 0; };
struct ShareRow {
    long long id = 0, revision = 0, expires = 0;
    std::string code, link, title, access, ownerId, ownerName;
    int live = 0, mine = 0;
};
/// The achievement ids pinned to my profile's showcase, as the last read of my own profile had them (Profile.cpp keeps it;
/// Achievements.cpp marks okay_achievement's rows with it).
std::vector<std::string>& PinnedAchievements();

/// The Marketplace's lists (Marketplace.cpp; kept there, behind a pointer, so this file stays the social parts' own).
struct MarketState;

}  // namespace okay::capi

struct okay_account;
namespace okay::capi {
/// Social.cpp's block list and my id, for Marketplace.cpp.
void ReadBlocksOf(okay_account* a);
bool BlockedNameOf(const okay_account* a, const std::string& name);
}  // namespace okay::capi

struct okay_account {
    std::filesystem::path dir, config;
    std::unique_ptr<okay::account::AccountService> svc;
    std::string message, username;
    // ---- Profile.cpp: my profile, the public profile open, and Settings.cpp's lists ----
    std::string pName, pBio, pAvatar, pCode, pStatus, pFav, pLocation;
    okay::ProfileBundle person;                          // okay_account_person_open's page
    std::string personTarget; bool personByName = false; // what it opened (read again after an action)
    long long personSeconds = 0; int personPoints = 0;
    std::vector<std::pair<std::string, std::string>> blockedView;   // okay_account_blocked's rows
    std::vector<okay::capi::FriendRow> friends;
    std::vector<okay::capi::InviteRow> invites;
    okay::feed::Feed feed;

    // ---- Social.cpp: messages, forums, game servers, blocks ----
    std::string myId;                                    // my account id (looked up once per sign-in)
    std::set<std::string> blocked;                       // the people I blocked (account ids)
    std::map<std::string, std::string> blockedNames;     // and the names saved with the blocks
    bool blocksRead = false;
    std::vector<okay::capi::ChatRow> chats;
    int chatUnread = 0;
    std::string openChat;                                // the conversation okay_account_chat_open read
    std::vector<okay::capi::MessageRow> chatMessages;
    bool chatHasOlder = false;                           // an older page of the open conversation exists
    int peerTyping = 0;                                  // the other person of the open direct chat is typing now
    long long peerRead = 0, peerSeenAt = 0;              // how far they read it, and when their app was last online
    std::vector<okay::capi::MemberRow> members;          // the group okay_account_group_members_refresh read
    std::vector<okay::capi::StarRow> stars;              // okay_account_starred: the saved messages read last
    std::vector<okay::capi::EditRow> editVersions;       // okay_account_chat_edit_history: the earlier versions read last
    std::vector<okay::capi::StarRow> searchHits;         // okay_account_chat_search: the messages found last (newest first)
    std::vector<okay::capi::SectionRow> sections;
    std::vector<okay::ForumThread> forumThreads;         // every thread the last forums refresh read
    std::vector<okay::ForumThread> threadView;           // the ones okay_account_forum_threads_in picked
    long long openThread = 0;
    std::vector<okay::ForumPost> forumPosts;
    std::vector<okay::capi::ServerRow> servers;
    std::shared_ptr<okay::capi::MarketState> market;     // Marketplace.cpp: the listings, the picked ones, the reviews
    // ---- Forums.cpp and Servers.cpp ----
    bool forumStaff = false;                             // staff moderate every section and the general board
    std::unique_ptr<okay::ServerQueryRound> ping;        // the servers being pinged (okay_account_servers_ping)
    std::vector<std::size_t> pingRows;                   // which server each of its targets is
    std::unique_ptr<okay::PlayerQueryRound> playersAsk;  // who is playing on one server (okay_account_server_players)
    std::string playersOf;                               // that server's address
    int playersState = 0;                                // OKAY_PING_* for that question
    std::vector<okay::ServerPlayer> serverPlayers;

    // ---- Cloud.cpp: cloud projects and shared games ----
    std::string cloudStatusId;                           // okay_cloud_status's project id
    std::vector<okay::capi::CloudRow> cloudProjects;
    std::vector<okay::capi::ShareRow> shares;
    okay::capi::ShareRow lastShare;                      // okay_share_create's / okay_share_join's answer

    std::filesystem::path SessionFile() const { return config / "session.txt"; }
    std::filesystem::path FeedFile() const { return dir / "notifications.cfg"; }

    /// After a sign-in, a sign-out or a refresh: the name to show, and in the browser the session copied to the page's storage
    /// (the page's own files are gone after a reload). Another person (or nobody) signed in: what was read for the last one is
    /// forgotten. Account.cpp.
    void Changed();
    int Say(int code, const std::string& words) {
        message = words;
        return code == OKAY_OK ? (int)OKAY_OK : okay::capi::Fail(code, words);
    }
    /// Read the friends and requests (okay::Friends::List) into `friends`; false when signed out.
    /// A read that fails (`failed`, when given, is set) keeps the list read before; signed out clears it.
    bool ReadFriends(bool* failed = nullptr) {
        if (failed) *failed = false;
        if (!svc->IsLoggedIn()) { friends.clear(); return false; }
        const unsigned before = svc->ReadFailures();
        const std::vector<okay::Friend> list = okay::Friends(*svc).List();
        if (svc->ReadFailures() != before) { if (failed) *failed = true; return true; }
        friends.clear();
        for (const okay::Friend& f : list) {
            okay::capi::FriendRow r;
            r.id = f.id;
            r.name = f.display.empty() ? f.username : f.display;
            r.username = f.username;
            r.row = f.rowId;
            r.pending = f.status == "pending" ? 1 : 0;
            r.incoming = f.incoming ? 1 : 0;
            r.online = f.online ? 1 : 0;
            if (r.pending) r.line = r.incoming ? "Wants to be your friend" : "Request sent";
            else if (!f.playing.empty()) r.line = f.playing;
            else r.line = f.online ? "Online" : "Offline";
            friends.push_back(r);
        }
        return true;
    }
    /// Forget everything read for the person signed in (Social.cpp's lists, the block list, my id).
    void ForgetSocial() {
        myId.clear();
        blocked.clear(); blockedNames.clear(); blocksRead = false;
        chats.clear(); chatUnread = 0; openChat.clear(); chatMessages.clear();
        chatHasOlder = false; peerTyping = 0; peerRead = peerSeenAt = 0; members.clear(); stars.clear();
        sections.clear(); forumThreads.clear(); threadView.clear(); openThread = 0; forumPosts.clear();
        servers.clear();
        forumStaff = false;
        ping.reset(); pingRows.clear(); playersAsk.reset(); playersOf.clear(); playersState = 0; serverPlayers.clear();
        cloudStatusId.clear(); cloudProjects.clear(); shares.clear(); lastShare = {};
        person = okay::ProfileBundle(); personTarget.clear();
        blockedView.clear();
    }
};

namespace okay::capi {
/// Tells a read that failed from one that found nothing (AccountService::ReadFailures): make one before the reads of a refresh,
/// ask Failed() after them, and answer with Error(), which says why in plain words and keeps the data read before.
struct ReadWatch {
    okay_account* a;
    unsigned before;
    explicit ReadWatch(okay_account* acct) : a(acct), before(acct->svc->ReadFailures()) {}
    bool Failed() const { return a->svc->ReadFailures() != before; }
    int Error() const { return a->Say(OKAY_ERR, a->svc->ReadFailureWords()); }
};
/// My account id (okay::Messages::MyUserId: looked up by username once per sign-in). Social.cpp.
const std::string& MyId(okay_account* a);
/// The people I blocked (okay::BlockList::Fetch), read once per sign-in and kept up to date by block and unblock. Social.cpp.
void ReadBlocks(okay_account* a);
/// A name (a forum author, a group sender) belongs to someone I blocked. Social.cpp.
bool BlockedName(const okay_account* a, const std::string& name);
}  // namespace okay::capi
