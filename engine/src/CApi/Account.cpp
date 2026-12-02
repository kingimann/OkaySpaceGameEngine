// Engine C interface, the account part (okay/CApi/okay.h okay_account_*): sign-in, the profile, friends and requests, game
// invites, the bell's notification feed and deleting the account, for another front end (the Rust app in rust/). Every call
// goes to the code the launcher and OkayConsole already use: okay::account::AccountService (the session, Supabase's email and
// password sign-in, token refresh), okay::Friends (profile and friendships), okay::Invites with ViewInvite (game invites in
// words), okay::feed::Feed (notifications.cfg, the launcher's file and format) and okay::account::data (DeleteConfirmed,
// BuildDeleteRequest, SendDelete, MapDeleteResponse). Requests go through the service's transport: the HTTP seam, a function
// the caller gives (okay_account_set_http: tests answer as a fake server), or in the browser the page's own fetch
// (okay/Platform/WebFetch.hpp), where the saved sign-in is also kept in the page's storage. Our own code.
#include "AccountState.hpp"   // struct okay_account (Social.cpp reads it too)

#include "AccountSetup.hpp"       // shared/: which account server, the launcher's rule
#include "okay/Platform/Account/AccountData.hpp"
#include "okay/Platform/Account/AccountService.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Invites.hpp"
#include "okay/Platform/Platform.hpp"
#if defined(__EMSCRIPTEN__)
#include "okay/Platform/WebFetch.hpp"
#endif

#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifndef OKAY_DEFAULT_ACCOUNT_URL
#define OKAY_DEFAULT_ACCOUNT_URL ""
#endif
#ifndef OKAY_DEFAULT_ACCOUNT_KEY
#define OKAY_DEFAULT_ACCOUNT_KEY ""
#endif

namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;

std::unique_ptr<okay::account::AccountService> okay::capi::OpenAccountService(const fs::path& dataDir, const fs::path& configDir) {
    const std::string url = okayaccountsetup::FromEnvOrFile(dataDir, "OKAY_ACCOUNT_SERVER", "account_server.txt");
    std::string key = okayaccountsetup::FromEnvOrFile(dataDir, "OKAY_ACCOUNT_API_KEY", "account_apikey.txt");
    if (key.empty()) key = OKAY_DEFAULT_ACCOUNT_KEY;
    return std::unique_ptr<okay::account::AccountService>(new okay::account::AccountService(
        configDir.empty() ? okay::account::DefaultConfigDir(dataDir) : configDir,
        okay::account::detail::ChooseServerUrl(url, OKAY_DEFAULT_ACCOUNT_URL), key));
}

struct okay_http_reply {
    okay::http::Result result;
};

okay::http::Result okay::capi::CallHttpFn(okay_http_fn fn, void* user, const std::string& method, const std::string& url,
                                          const std::string& headers, const std::string& body) {
    okay_http_reply reply;
    fn(user, method.c_str(), url.c_str(), headers.c_str(), body.c_str(), &reply);
    if (!reply.result.reached) reply.result.error = "no answer";
    return reply.result;
}

void okay_http_reply_set(okay_http_reply* reply, int status, const char* body, size_t len) {
    if (!reply || status <= 0) return;
    reply->result.reached = true;
    reply->result.status = status;
    reply->result.body.assign(body ? body : "", body ? len : 0);
}

namespace {
#if defined(__EMSCRIPTEN__)
const char* const kWebSessionKey = "okayspace.session";   // the page's localStorage key for the saved sign-in (session.txt)
#endif
}  // namespace

using okay::capi::FriendRow;
using okay::capi::InviteRow;

void okay_account::Changed() {
    const std::string before = username;
    username = svc->IsLoggedIn() ? svc->CurrentSession().username : std::string();
    if (username != before) ForgetSocial();
#if defined(__EMSCRIPTEN__)
    std::ifstream f(SessionFile(), std::ios::binary);
    std::ostringstream ss;
    if (f) ss << f.rdbuf();
    okay::platform::web::StorageSet(kWebSessionKey, svc->IsLoggedIn() ? ss.str() : std::string());
#endif
}

extern "C" {

okay_account* okay_account_open(const char* data_dir, const char* config_dir) {
    return okay::capi::GuardPtr<okay_account>([&]() -> okay_account* {
        std::unique_ptr<okay_account> a(new okay_account());
        a->dir = okay::capi::DataFolder(data_dir);
        std::error_code ec;
        if (!fs::is_directory(a->dir, ec)) { Fail(OKAY_ERR_NOT_FOUND, "no such folder: " + a->dir.u8string()); return nullptr; }
        a->config = config_dir && *config_dir ? fs::u8path(config_dir) : okay::account::DefaultConfigDir(a->dir);
#if defined(__EMSCRIPTEN__)
        {   // the page's saved sign-in back into session.txt before the service reads it
            const std::string saved = okay::platform::web::StorageGet(kWebSessionKey);
            fs::create_directories(a->config, ec);
            if (!saved.empty()) { std::ofstream f(a->SessionFile(), std::ios::binary | std::ios::trunc); f << saved; }
        }
#endif
        a->svc = okay::capi::OpenAccountService(a->dir, a->config);
#if defined(__EMSCRIPTEN__)
        a->svc->SetTransport(okay::platform::web::Fetch);
#endif
        a->Changed();
        return a.release();
    });
}

void okay_account_close(okay_account* a) { delete a; }
const char* okay_account_message(okay_account* a) { return a ? a->message.c_str() : ""; }
int okay_account_online(okay_account* a) { return a && a->svc->IsOnline() ? 1 : 0; }
int okay_account_signed_in(okay_account* a) { return a && a->svc->IsLoggedIn() ? 1 : 0; }
const char* okay_account_username(okay_account* a) { return a ? a->username.c_str() : ""; }

int okay_account_sign_in(okay_account* a, const char* email, const char* password) {
    return Guard([&] {
        if (!a || !email || !password) return Fail(OKAY_ERR_ARGUMENT, "null account, email or password");
        const okay::account::Result r = a->svc->Login(email, password);
        a->Changed();
        if (!r.ok) return a->Say(OKAY_ERR, r.error);
        okay::Friends(*a->svc).EnsureProfile();   // the profile row and friend code, as the launcher makes them on sign-in
        return a->Say(OKAY_OK, "Signed in as " + a->username + ".");
    });
}

int okay_account_sign_up(okay_account* a, const char* email, const char* password, const char* username) {
    return Guard([&] {
        if (!a || !email || !password) return Fail(OKAY_ERR_ARGUMENT, "null account, email or password");
        const okay::account::Result r = a->svc->Register(email, password, username ? username : "");
        a->Changed();
        if (!r.ok) return a->Say(OKAY_ERR, r.error);
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR, "Check your email to confirm your account, then sign in.");
        okay::Friends(*a->svc).EnsureProfile();   // the profile row and friend code, as on sign-in
        return a->Say(OKAY_OK, "Account made. Signed in as " + a->username + ".");
    });
}

int okay_account_request_password_reset(okay_account* a, const char* email) {
    return Guard([&] {
        if (!a || !email) return Fail(OKAY_ERR_ARGUMENT, "null account or email");
        const okay::account::Result r = a->svc->RequestPasswordReset(email);
        if (!r.ok) return a->Say(OKAY_ERR, r.error);
        return a->Say(OKAY_OK, "Check your email for a reset code.");
    });
}

int okay_account_reset_password(okay_account* a, const char* email, const char* code, const char* new_password) {
    return Guard([&] {
        if (!a || !email || !code || !new_password) return Fail(OKAY_ERR_ARGUMENT, "null account, email, code or password");
        const okay::account::Result r = a->svc->ResetPasswordWithCode(email, code, new_password);
        if (!r.ok) return a->Say(OKAY_ERR, r.error);
        return a->Say(OKAY_OK, "Password changed. Sign in with your new password.");
    });
}

int okay_account_sign_out(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->svc->Logout();
        a->friends.clear();
        a->invites.clear();
        a->Changed();
        return a->Say(OKAY_OK, "Signed out.");
    });
}

int okay_account_keep_alive(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return 0;
        a->svc->RefreshIfExpiring();
        if (a->svc->CheckSession() == okay::account::SessionCheck::Rejected) {
            a->svc->Logout();
            a->Changed();
            a->message = "Your session ended. Sign in again.";
            return 0;
        }
        a->Changed();
        return a->svc->IsLoggedIn() ? 1 : 0;
    });
}

int okay_account_profile(okay_account* a, okay_profile_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Friends f(*a->svc);
        const okay::Friend me = f.MyProfile();
        if (me.id.empty()) return a->Say(OKAY_ERR, "The profile could not be read from the server.");
        a->pName = me.display; a->pBio = me.bio; a->pAvatar = me.avatar; a->pCode = f.MyCode();
        out->display_name = a->pName.c_str();
        out->bio = a->pBio.c_str();
        out->avatar_url = a->pAvatar.c_str();
        out->friend_code = a->pCode.c_str();
        return (int)OKAY_OK;
    });
}

int okay_account_set_profile(okay_account* a, const char* display_name, const char* bio, const char* avatar_url) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Friends f(*a->svc);
        bool ok = true;
        if (display_name) ok = f.SetDisplayName(display_name) && ok;
        if (bio) ok = f.SetBio(bio) && ok;
        if (avatar_url) ok = f.SetAvatar(avatar_url) && ok;
        return ok ? a->Say(OKAY_OK, "Profile saved.") : a->Say(OKAY_ERR, "The profile could not be saved. Check the connection and try again.");
    });
}

int okay_account_friends_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->ReadFriends()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        return (int)OKAY_OK;
    });
}
int okay_account_friend_count(okay_account* a) { return a ? (int)a->friends.size() : 0; }
int okay_account_friend(okay_account* a, int index, okay_friend_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->friends.size()) return Fail(OKAY_ERR_ARGUMENT, "no such friend");
    const FriendRow& r = a->friends[(std::size_t)index];
    out->name = r.name.c_str(); out->username = r.username.c_str(); out->line = r.line.c_str();
    out->row = r.row; out->pending = r.pending; out->incoming = r.incoming; out->online = r.online;
    return OKAY_OK;
}
int okay_account_friend_accept(okay_account* a, int64_t row) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!okay::Friends(*a->svc).Accept((long)row)) return a->Say(OKAY_ERR, "The request could not be accepted.");
        return a->Say(OKAY_OK, "Friend request accepted.");
    });
}
int okay_account_friend_decline(okay_account* a, int64_t row) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!okay::Friends(*a->svc).Remove((long)row)) return a->Say(OKAY_ERR, "The request could not be declined.");
        return a->Say(OKAY_OK, "Declined.");
    });
}
int okay_account_friend_request(okay_account* a, const char* who) {
    return Guard([&] {
        if (!a || !who || !*who) return Fail(OKAY_ERR_ARGUMENT, "name a player");
        okay::Friends f(*a->svc);
        std::string err;
        const std::string w = who;
        // A friend code is the launcher's short upper-case code; anything else is a username.
        bool ok = f.Request(w, &err);
        if (!ok && w.size() <= 10) { std::string e2; if (f.RequestByCode(w, &e2)) ok = true; }
        return ok ? a->Say(OKAY_OK, "Friend request sent to " + w + ".") : a->Say(OKAY_ERR, err.empty() ? "The request could not be sent." : err);
    });
}

int okay_account_invites_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        a->invites.clear();
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Invites inv(*a->svc);
        std::vector<okay::GameInvite> list = inv.Incoming();
        if (inv.SupportState() == okay::Invites::Support::Missing) return a->Say(OKAY_ERR, okay::Invites::SetupNote());
        const long now = (long)std::time(nullptr);
        for (okay::GameInvite& g : list) {
            for (const FriendRow& f : a->friends)   // the sender's name, from the friend list (only friends can invite)
                if (!f.id.empty() && f.id == g.senderId) g.senderName = f.name;
            okay::InviteView v = okay::ViewInvite(g, now, okay::PresenceSeen::Unknown, "");
            InviteRow r;
            r.id = g.id; r.text = v.text; r.sub = v.sub; r.canAccept = v.canAccept ? 1 : 0;
            a->invites.push_back(r);
        }
        return (int)OKAY_OK;
    });
}
int okay_account_invite_count(okay_account* a) { return a ? (int)a->invites.size() : 0; }
int okay_account_invite(okay_account* a, int index, okay_invite_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->invites.size()) return Fail(OKAY_ERR_ARGUMENT, "no such invite");
    const InviteRow& r = a->invites[(std::size_t)index];
    out->id = r.id; out->text = r.text.c_str(); out->sub = r.sub.c_str(); out->can_accept = r.canAccept;
    return OKAY_OK;
}
int okay_account_invite_respond(okay_account* a, int64_t id, int accept) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        const std::string answer = okay::Invites(*a->svc).Respond((long)id, accept != 0);
        if (answer.empty()) return a->Say(OKAY_ERR, "The server did not answer. Try again.");
        a->message = okay::InviteAnswerText(answer);
        return okay::InviteAnswerOk(answer) ? (int)OKAY_OK : Fail(OKAY_ERR_REFUSED, a->message);
    });
}

int okay_account_notifications_refresh(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        const long wall = (long)std::time(nullptr);
        const std::uint32_t ticks = (std::uint32_t)okay::platform::TicksMs();
        a->feed = okay::feed::Feed();
        a->feed.Load(a->FeedFile().u8string(), ticks, wall);
        // What the server says now, as the launcher's bell words it (one line for the requests, one per invite).
        int incoming = 0;
        for (const FriendRow& f : a->friends) incoming += f.pending && f.incoming;
        if (incoming > 0)
            a->feed.Upsert("friend-requests", "Friend requests",
                           incoming == 1 ? "1 person wants to be your friend." : std::to_string(incoming) + " people want to be your friend.",
                           okay::feed::Friend, -1, ticks, wall);
        else a->feed.Remove("friend-requests");
        for (const InviteRow& i : a->invites)
            if (i.canAccept) a->feed.Upsert("invite:" + std::to_string(i.id), "Game invite", i.text, okay::feed::Message, -1, ticks, wall);
        a->feed.Save(a->FeedFile().u8string());
        return (int)OKAY_OK;
    });
}
int okay_account_notification_count(okay_account* a) { return a ? (int)a->feed.items.size() : 0; }
int okay_account_notification(okay_account* a, int index, okay_notification_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->feed.items.size()) return Fail(OKAY_ERR_ARGUMENT, "no such notification");
    const okay::feed::Item& n = a->feed.items[(std::size_t)index];
    out->key = n.key.c_str(); out->title = n.title.c_str(); out->body = n.body.c_str();
    out->read = n.read ? 1 : 0; out->time = n.wall;
    return OKAY_OK;
}
int okay_account_notification_read(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (key) { if (!a->feed.MarkRead(key)) return Fail(OKAY_ERR_NOT_FOUND, std::string("no notification ") + key); }
        else a->feed.MarkAllRead();
        a->feed.Save(a->FeedFile().u8string());
        return (int)OKAY_OK;
    });
}
int okay_account_notification_clear(okay_account* a, const char* key) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (key) a->feed.Clear(key); else a->feed.ClearAll();
        a->feed.Save(a->FeedFile().u8string());
        return (int)OKAY_OK;
    });
}

int okay_account_delete_ready(okay_account* a, const char* typed, const char* password, int understood) {
    if (!a || !a->svc->IsLoggedIn()) return 0;
    return okay::account::data::DeleteConfirmed(typed ? typed : "", a->username, password ? password : "", understood != 0) ? 1 : 0;
}

int okay_account_delete(okay_account* a, const char* typed, const char* password, int understood) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!okay_account_delete_ready(a, typed, password, understood))
            return a->Say(OKAY_ERR_REFUSED, "Type your username, your password and tick the box first. Nothing was deleted.");
        namespace data = okay::account::data;
        const data::DeleteOutcome o = data::MapDeleteResponse(data::SendDelete(*a->svc, data::BuildDeleteRequest(a->username, password)));
        if (o.signOut) { a->svc->Logout(); a->friends.clear(); a->invites.clear(); a->Changed(); }
        return a->Say(o.ok ? OKAY_OK : OKAY_ERR, o.message);
    });
}

int okay_account_set_http(okay_account* a, okay_http_fn fn, void* user) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!fn) {
#if defined(__EMSCRIPTEN__)
            a->svc->SetTransport(okay::platform::web::Fetch);
#else
            a->svc->SetTransport(nullptr);
#endif
            return (int)OKAY_OK;
        }
        a->svc->SetTransport([fn, user](const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                                        const std::string& body) {
            std::string h;
            for (const std::string& line : headers) { if (!h.empty()) h += '\n'; h += line; }
            return okay::capi::CallHttpFn(fn, user, method, url, h, body);
        });
        return (int)OKAY_OK;
    });
}

}  // extern "C"
