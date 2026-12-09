// Engine C interface, profiles (okay/CApi/okay.h): your profile with every field the launcher's Account page edits, the profile
// colours, your online status, and somebody's public profile with what you can do there (be friends, follow, pin achievements to
// your showcase). Every call is the code the launcher already uses: okay::Friends (my profile row, presence), okay::Profiles
// (public profiles, follows, the showcase, the achievements mirror), shared/ProfileColours.hpp (the colour table) and
// launcher/FriendsList.hpp (the status words and presence text). This file only carries their answers across. Moved here from
// Account.cpp (okay_account_profile, okay_account_set_profile) and grown in place. Our own code; no <mutex>/<thread> (rule 21a).
#include "AccountState.hpp"   // struct okay_account

#include "FriendsList.hpp"       // launcher/: okayfriends (your own status)
#include "ProfileColours.hpp"    // shared/: okay::profilecolours
#include "okay/Platform/Achievements.hpp"
#include "okay/Platform/Friends.hpp"
#include "okay/Platform/Profiles.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;

std::vector<std::string>& okay::capi::PinnedAchievements() {
    static std::vector<std::string> pins;
    return pins;
}

namespace {

/// Read the open profile again (after an action), keeping my showcase pins for okay_achievement.
void LoadPerson(okay_account* a) {
    a->person = okay::Profiles(*a->svc).Load(a->personTarget, a->personByName);
    a->personSeconds = 0;
    for (const okay::PlaytimeEntry& e : a->person.playtime) a->personSeconds += e.seconds;
    a->personPoints = okay::Achievements::TotalPoints(a->person.achievements);
    if (a->person.found && a->person.isMe) okay::capi::PinnedAchievements() = a->person.p.showcaseAch;
}

bool Pinned(const okay_account* a, const std::string& id) {
    const auto& pins = a->person.p.showcaseAch;
    return std::find(pins.begin(), pins.end(), id) != pins.end();
}

unsigned char Byte(float v) { return (unsigned char)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }

}  // namespace

extern "C" {

int okay_account_profile(okay_account* a, okay_profile_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Friends f(*a->svc);
        const okay::Friend me = f.MyProfile();
        if (me.id.empty()) return a->Say(OKAY_ERR, "The profile could not be read from the server.");
        a->pName = me.display; a->pBio = me.bio; a->pAvatar = me.avatar; a->pCode = f.MyCode();
        a->pStatus = me.customStatus; a->pFav = me.favoriteGame; a->pLocation = me.location;
        out->display_name = a->pName.c_str();
        out->bio = a->pBio.c_str();
        out->avatar_url = a->pAvatar.c_str();
        out->friend_code = a->pCode.c_str();
        out->status = a->pStatus.c_str();
        out->favorite_game = a->pFav.c_str();
        out->location = a->pLocation.c_str();
        out->accent = me.accent;
        return (int)OKAY_OK;
    });
}

int okay_account_set_profile(okay_account* a, const okay_profile_info* c) {
    return Guard([&] {
        if (!a || !c) return Fail(OKAY_ERR_ARGUMENT, "null account or changes");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        okay::Friends f(*a->svc);
        std::vector<std::string> failed;
        auto save = [&](const char* v, const char* what, auto&& set) { if (v && !set(std::string(v))) failed.push_back(what); };
        save(c->display_name, "display name", [&](const std::string& v) { return f.SetDisplayName(v); });
        save(c->bio, "about me", [&](const std::string& v) { return f.SetBio(v); });
        save(c->avatar_url, "picture", [&](const std::string& v) { return f.SetAvatar(v); });
        save(c->status, "status", [&](const std::string& v) { return f.SetStatus(v); });
        save(c->favorite_game, "favourite game", [&](const std::string& v) { return f.SetFavoriteGame(v); });
        save(c->location, "location", [&](const std::string& v) { return f.SetLocation(v); });
        if (c->accent >= 0 && !f.SetAccent(std::min(c->accent, okay::profilecolours::kCount - 1))) failed.push_back("profile colour");
        if (failed.empty()) return a->Say(OKAY_OK, "Profile saved.");
        std::string list;
        for (std::size_t i = 0; i < failed.size(); ++i) list += (i ? (i + 1 == failed.size() ? " and " : ", ") : "") + failed[i];
        return a->Say(OKAY_ERR, "Your " + list + " could not be saved. Check the words and the connection, then try again.");
    });
}

int okay_profile_color_count(void) { return okay::profilecolours::kCount; }
const char* okay_profile_color_name(int index) { return okay::profilecolours::At(index).name; }
unsigned okay_profile_color(int index) {
    const okay::profilecolours::Colour& c = okay::profilecolours::At(index);
    return (unsigned)Byte(c.r) | ((unsigned)Byte(c.g) << 8) | ((unsigned)Byte(c.b) << 16) | (255u << 24);
}

int okay_account_set_online_status(okay_account* a, int status) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        status = okayfriends::ClampStatus(status);
        okay::Friends f(*a->svc);
        if (status == okayfriends::kInvisible) f.GoOffline();
        else f.MarkPresence(okayfriends::MyPresenceText(status, std::string()));
        return a->Say(OKAY_OK, std::string("Your status is ") + okayfriends::MyStatusLabel(status) + ": " +
                                   okayfriends::MyStatusHint(status) + ".");
    });
}
const char* okay_online_status_label(int status) { return okayfriends::MyStatusLabel(status); }

int okay_account_person_open(okay_account* a, const char* who, int by_username) {
    return Guard([&] {
        if (!a || !who || !*who) return Fail(OKAY_ERR_ARGUMENT, "null account or nobody named");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to see profiles.");
        a->personTarget = who;
        a->personByName = by_username != 0;
        LoadPerson(a);
        if (a->person.found) return (int)OKAY_OK;
        if (!a->person.reached) return a->Say(OKAY_ERR, "No connection to the server. Try again.");
        if (a->person.failed) return a->Say(OKAY_ERR, "The profile could not be read. Try again.");
        return a->Say(OKAY_ERR_NOT_FOUND, "There is no player called " + std::string(who) + ".");
    });
}

int okay_account_person(okay_account* a, okay_person_info* out) {
    if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
    if (!a->person.found) return Fail(OKAY_ERR_NOT_FOUND, "no profile is open");
    const okay::ProfileBundle& b = a->person;
    const okay::PublicProfile& p = b.p;
    out->id = p.id.c_str(); out->username = p.username.c_str(); out->display_name = p.display.c_str();
    out->avatar_url = p.avatar.c_str(); out->bio = p.bio.c_str(); out->status = p.customStatus.c_str();
    out->favorite_game = p.favoriteGame.c_str(); out->location = p.location.c_str(); out->playing = p.playing.c_str();
    out->friend_status = b.friendStatus.c_str(); out->friend_row = b.friendRow;
    out->last_seen = p.lastSeen; out->member_since = p.memberSince; out->seconds_played = a->personSeconds;
    out->accent = p.accent; out->banner_accent = p.bannerAccent; out->online = p.online ? 1 : 0; out->verified = p.verified ? 1 : 0;
    out->is_me = b.isMe ? 1 : 0; out->incoming = b.incoming ? 1 : 0;
    out->friends = b.friends; out->followers = b.followSupported ? b.followers : -1; out->following = b.followSupported ? b.following : -1;
    out->i_follow = b.iFollow ? 1 : 0; out->follows_me = b.followsMe ? 1 : 0;
    out->achievements_shown = b.achSupported ? 1 : 0; out->achievement_points = a->personPoints;
    out->games_played = (int)b.playtime.size();
    return OKAY_OK;
}

int okay_account_person_achievement_count(okay_account* a) { return a ? (int)a->person.achievements.size() : 0; }
int okay_account_person_achievement(okay_account* a, int index, okay_achievement_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->person.achievements.size()) return Fail(OKAY_ERR_ARGUMENT, "no such achievement");
    const okay::Achievement& x = a->person.achievements[(std::size_t)index];
    out->id = x.id.c_str(); out->label = x.label.c_str(); out->when = x.when; out->points = x.points; out->pinned = Pinned(a, x.id) ? 1 : 0;
    return OKAY_OK;
}
int okay_account_person_playtime_count(okay_account* a) { return a ? (int)a->person.playtime.size() : 0; }
int okay_account_person_playtime(okay_account* a, int index, okay_playtime_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->person.playtime.size()) return Fail(OKAY_ERR_ARGUMENT, "no such game");
    const okay::PlaytimeEntry& e = a->person.playtime[(std::size_t)index];
    out->key = e.key.c_str(); out->title = (e.title.empty() ? e.key : e.title).c_str();
    out->seconds = e.seconds; out->last_played = e.lastPlayed;
    return OKAY_OK;
}
int okay_account_person_activity_count(okay_account* a) { return a ? (int)a->person.activity.size() : 0; }
int okay_account_person_activity(okay_account* a, int index, okay_activity_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->person.activity.size()) return Fail(OKAY_ERR_ARGUMENT, "no such activity");
    const okay::FriendEvent& e = a->person.activity[(std::size_t)index];
    out->kind = e.kind.c_str(); out->detail = e.detail.c_str(); out->when = e.when;
    return OKAY_OK;
}
int okay_account_person_badge_count(okay_account* a) { return a ? (int)a->person.badges.size() : 0; }
const char* okay_account_person_badge(okay_account* a, int index) {
    if (!a || index < 0 || index >= (int)a->person.badges.size()) return "";
    return a->person.badges[(std::size_t)index].c_str();
}

int okay_account_person_add_friend(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->person.found || a->person.isMe) return Fail(OKAY_ERR_NOT_FOUND, "no one else's profile is open");
        if (!a->person.friendStatus.empty()) return a->Say(OKAY_ERR_REFUSED, "You are already friends, or a request is waiting.");
        if (!okay::Profiles(*a->svc).AddFriend(a->person.p.id)) return a->Say(OKAY_ERR, "The friend request could not be sent.");
        const std::string who = a->person.p.display;
        LoadPerson(a);
        return a->Say(OKAY_OK, "Friend request sent to " + who + ".");
    });
}
int okay_account_person_accept(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->person.found || !a->person.incoming || a->person.friendStatus != "pending")
            return Fail(OKAY_ERR_NOT_FOUND, "no request from them to accept");
        if (!okay::Profiles(*a->svc).Accept(a->person.friendRow)) return a->Say(OKAY_ERR, "The request could not be accepted.");
        LoadPerson(a);
        return a->Say(OKAY_OK, "You are now friends.");
    });
}
int okay_account_person_unfriend(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->person.found || a->person.friendRow <= 0) return Fail(OKAY_ERR_NOT_FOUND, "you are not friends");
        const bool wasFriend = a->person.friendStatus == "accepted";
        if (!okay::Profiles(*a->svc).Remove(a->person.friendRow)) return a->Say(OKAY_ERR, "That could not be done. Try again.");
        LoadPerson(a);
        return a->Say(OKAY_OK, wasFriend ? "Removed from your friends." : "Request taken back.");
    });
}
int okay_account_person_follow(okay_account* a, int follow) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->person.found || a->person.isMe) return Fail(OKAY_ERR_NOT_FOUND, "no one else's profile is open");
        if (!a->person.followSupported) return a->Say(OKAY_ERR, "Following is not set up on this server yet (docs/sql/follows.sql).");
        okay::Profiles pr(*a->svc);
        const bool ok = follow ? pr.Follow(a->person.p.id) : pr.Unfollow(a->person.p.id);
        if (!ok) return a->Say(OKAY_ERR, "That could not be done. Try again.");
        const std::string who = a->person.p.display;
        LoadPerson(a);
        return a->Say(OKAY_OK, follow ? "You follow " + who + " now." : "You no longer follow " + who + ".");
    });
}

int okay_account_set_showcase(okay_account* a, const char* const* ids, int count) {
    return Guard([&] {
        if (!a || (count > 0 && !ids)) return Fail(OKAY_ERR_ARGUMENT, "null account or ids");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (count > 6) return a->Say(OKAY_ERR_ARGUMENT, "At most 6 achievements fit on your profile.");
        std::vector<std::string> pins;
        for (int i = 0; i < count; ++i) if (ids[i] && *ids[i]) pins.push_back(ids[i]);
        const bool mine = a->person.found && a->person.isMe;
        const std::vector<std::int64_t> games = mine ? a->person.p.showcaseGames : std::vector<std::int64_t>();
        if (!okay::Profiles(*a->svc).SaveShowcase(pins, games, mine ? a->person.p.bannerAccent : -1))
            return a->Say(OKAY_ERR, "Your showcase could not be saved (the server may not have docs/sql/profile_showcase.sql yet).");
        okay::capi::PinnedAchievements() = pins;
        if (mine) a->person.p.showcaseAch = pins;
        return a->Say(OKAY_OK, pins.empty() ? "Nothing is pinned to your profile now." : "Pinned to your profile.");
    });
}

int okay_account_person_social_count(okay_account* a) { return a && a->person.found ? (int)a->person.p.socials.size() : 0; }
int okay_account_person_social(okay_account* a, int index, const char** key, const char** value) {
    if (!a || !a->person.found || index < 0 || index >= (int)a->person.p.socials.size()) return Fail(OKAY_ERR_ARGUMENT, "no such link");
    const auto& kv = a->person.p.socials[(std::size_t)index];
    if (key) *key = kv.first.c_str();
    if (value) *value = kv.second.c_str();
    return OKAY_OK;
}
int okay_account_set_social_links(okay_account* a, const char* const* keys, const char* const* values, int count) {
    return Guard([&] {
        if (!a || (count > 0 && (!keys || !values))) return Fail(OKAY_ERR_ARGUMENT, "null account or links");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (count > 12) return a->Say(OKAY_ERR_ARGUMENT, "At most 12 links fit on your profile.");
        std::vector<std::pair<std::string, std::string>> links;
        for (int i = 0; i < count; ++i)
            if (keys[i] && values[i] && *keys[i] && *values[i]) links.emplace_back(keys[i], values[i]);
        if (!okay::Profiles(*a->svc).SaveSocialLinks(links))
            return a->Say(OKAY_ERR, "Your links could not be saved (the server may not have docs/sql/profile_extras.sql yet).");
        if (a->person.found && a->person.isMe) a->person.p.socials = links;
        return a->Say(OKAY_OK, links.empty() ? "Your links are cleared." : "Your links are saved.");
    });
}

namespace {
/// My own profile open, so a showcase save keeps what is not being changed.
bool MineOpen(okay_account* a) {
    if (a->person.found && a->person.isMe) return true;
    a->personTarget = a->svc->CurrentSession().username;
    a->personByName = true;
    LoadPerson(a);
    return a->person.found && a->person.isMe;
}
}  // namespace

int okay_account_person_showcase_game_count(okay_account* a) { return a && a->person.found ? (int)a->person.p.showcaseGames.size() : 0; }
int64_t okay_account_person_showcase_game(okay_account* a, int index) {
    if (!a || !a->person.found || index < 0 || index >= (int)a->person.p.showcaseGames.size()) return 0;
    return a->person.p.showcaseGames[(std::size_t)index];
}
int okay_account_set_showcase_games(okay_account* a, const int64_t* ids, int count) {
    return Guard([&] {
        if (!a || (count > 0 && !ids)) return Fail(OKAY_ERR_ARGUMENT, "null account or ids");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (count > 4) return a->Say(OKAY_ERR_ARGUMENT, "At most 4 games fit on your profile.");
        if (!MineOpen(a)) return a->Say(OKAY_ERR, "Your profile could not be read. Try again.");
        std::vector<std::int64_t> games;
        for (int i = 0; i < count; ++i)
            if (ids[i] > 0 && std::find(games.begin(), games.end(), (std::int64_t)ids[i]) == games.end()) games.push_back((std::int64_t)ids[i]);
        if (!okay::Profiles(*a->svc).SaveShowcase(a->person.p.showcaseAch, games, a->person.p.bannerAccent))
            return a->Say(OKAY_ERR, "Your games could not be saved (the server may not have docs/sql/profile_showcase.sql yet).");
        a->person.p.showcaseGames = games;
        return a->Say(OKAY_OK, games.empty() ? "No games are shown on your profile now." : "Your games are on your profile.");
    });
}
int okay_account_set_banner(okay_account* a, int colour) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        if (!MineOpen(a)) return a->Say(OKAY_ERR, "Your profile could not be read. Try again.");
        const int c = colour < 0 ? -1 : std::min(colour, okay::profilecolours::kCount - 1);
        if (!okay::Profiles(*a->svc).SaveShowcase(a->person.p.showcaseAch, a->person.p.showcaseGames, c))
            return a->Say(OKAY_ERR, "Your banner could not be saved (the server may not have docs/sql/profile_showcase.sql yet).");
        a->person.p.bannerAccent = c;
        return a->Say(OKAY_OK, c < 0 ? "Your banner follows your profile colour." : "Your banner colour is saved.");
    });
}

int okay_account_achievements_sync(okay_account* a) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const std::vector<okay::Achievement> all = okay::Achievements::All();
        if (all.empty()) return a->Say(OKAY_OK, "No achievements to show yet.");
        if (!okay::Profiles(*a->svc).SyncAchievements(all))
            return a->Say(OKAY_ERR, "Your achievements could not be copied to your profile (the server may not have docs/sql/profile_showcase.sql yet).");
        return a->Say(OKAY_OK, "Your achievements are on your profile.");
    });
}

}  // extern "C"
