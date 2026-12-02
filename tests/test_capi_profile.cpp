// The Engine C interface's profile, settings and achievements calls (Profile.cpp, Settings.cpp, Achievements.cpp), through the C
// header only, against a fake server (okay_account_set_http: no request leaves the process): every profile field saved, the
// profile colours, your status, somebody's public profile with its counts, achievements, time played, badges and activity, and
// being friends and following there; privacy settings read and saved, the block list, a new password, email and username,
// Download my data; your achievements on this device with points and level; appearance; the notification permission.
// Part of test_capi (tests/test_capi.cpp calls TestProfileSettings). Made-up people and addresses only.
#include "test_framework.hpp"
#include "okay/CApi/okay.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

const char* const kTok = "eyJhbGciOiJub25lIn0.eyJzdWIiOiJ1LW1lIiwiZXhwIjo0MTAyNDQ0ODAwfQ.sig";   // sub u-me, expires in 2100

struct Server {
    std::string lastPatch, lastPrivacy, lastUser, friendship;   // friendship: "" none, "pending" (mine), "accepted"
    bool following = false, privacyMissing = false;
    int exportReads = 0;
};

void Answer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    Server& s = *static_cast<Server*>(user);
    (void)headers;
    const std::string m = method, u = url, b = body ? body : "";
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    auto has = [&](const char* part) { return u.find(part) != std::string::npos; };
    if (has("/auth/v1/token?grant_type=password"))
        return say(200, std::string("{\"access_token\":\"") + kTok + "\",\"refresh_token\":\"r1\",\"user\":{\"user_metadata\":{\"username\":\"maya\"}}}");
    if (has("/auth/v1/user") && m == "PUT") { s.lastUser = b; return say(200, "{}"); }
    if (has("/rest/v1/rpc/profile_friend_count")) return say(200, "3");
    if (has("/rest/v1/rpc/follow_counts")) return say(200, std::string("[{\"followers\":") + (s.following ? "6" : "5") + ",\"following\":2}]");
    if (has("/rest/v1/follows")) {
        if (m == "POST") { s.following = true; return say(201, ""); }
        if (m == "DELETE") { s.following = false; return say(204, ""); }
        return say(200, s.following ? "[{\"follower\":\"u-me\",\"followee\":\"u-sam\"}]" : "[]");
    }
    if (has("/rest/v1/friendships")) {
        if (m == "POST") { s.friendship = "pending"; return say(201, ""); }
        if (m == "DELETE") { s.friendship.clear(); return say(204, ""); }
        if (s.friendship.empty()) return say(200, "[]");
        return say(200, "[{\"id\":9,\"status\":\"" + s.friendship + "\",\"requester\":\"u-me\",\"addressee\":\"u-sam\"}]");
    }
    if (has("/rest/v1/user_achievements")) {
        if (m == "POST") return say(201, "");
        return say(200, "[{\"ach_id\":\"first_win\",\"label\":\"First Victory\",\"unlocked_at\":\"2026-11-30T10:00:00Z\",\"points\":25},"
                        "{\"ach_id\":\"coin_hoarder\",\"label\":\"Coin Hoarder\",\"unlocked_at\":\"2026-11-01T10:00:00Z\",\"points\":10}]");
    }
    if (has("/rest/v1/user_playtime")) return say(200, "[{\"game_key\":\"star\",\"title\":\"Star Arena\",\"seconds\":7200,\"last_played\":\"2026-11-30T09:00:00Z\"}]");
    if (has("/rest/v1/profile_badges")) return say(200, "[{\"badge\":\"beta\"}]");
    if (has("/rest/v1/activity")) return say(200, "[{\"actor_name\":\"sam\",\"kind\":\"achievement\",\"detail\":\"First Victory\",\"created_at\":\"2026-11-30T10:00:00Z\"}]");
    if (has("/rest/v1/workshop_items")) return say(200, "[]");
    if (has("/rest/v1/privacy_settings")) {
        if (s.privacyMissing) return say(404, "{\"code\":\"PGRST205\"}");
        if (m == "POST") { s.lastPrivacy = b; return say(201, ""); }
        return say(200, "[{\"dm_from\":\"friends\",\"profile_visibility\":\"everyone\",\"online_visibility\":\"nobody\",\"friend_requests\":\"everyone\",\"calls_from\":\"friends\"}]");
    }
    if (has("/rest/v1/blocks")) return say(200, "[{\"blocked\":\"u-bob\",\"blocked_name\":\"bob\"}]");
    if (has("/rest/v1/profiles")) {   // profiles and profiles_visible
        if (m == "PATCH") { s.lastPatch += b; return say(204, ""); }
        if (m == "POST") return say(201, "");
        if (has("select=id&") || has("select=id,username&")) {
            if (has("username=eq.maya")) return say(200, "[{\"id\":\"u-me\"}]");
            if (has("username=eq.sam")) return say(200, "[{\"id\":\"u-sam\"}]");
            return say(200, "[]");
        }
        if (has("id=eq.u-sam"))
            return say(200, "[{\"id\":\"u-sam\",\"username\":\"sam\",\"display_name\":\"Sam\",\"bio\":\"Makes racing games\",\"accent\":2,"
                            "\"status\":\"Building a kart game\",\"favorite_game\":\"Star Arena\",\"location\":\"Lisbon\",\"playing\":\"\","
                            "\"last_seen\":\"2020-01-01T00:00:00Z\",\"created_at\":\"2025-05-01T00:00:00Z\",\"showcase_achievements\":[\"first_win\"],"
                            "\"showcase_games\":[],\"banner_accent\":null,\"social_links\":{},\"verified\":true}]");
        if (has("id=eq.u-me"))
            return say(200, "[{\"id\":\"u-me\",\"username\":\"maya\",\"friend_code\":\"MAYA42\",\"display_name\":\"Maya\",\"bio\":\"Hi\",\"avatar_url\":\"\","
                            "\"status\":\"Busy\",\"favorite_game\":\"Moss\",\"location\":\"Oslo\",\"accent\":3,\"showcase_achievements\":[\"night_owl\"],"
                            "\"showcase_games\":[4],\"banner_accent\":1}]");
        return say(200, "[]");
    }
    if (has("/rest/v1/") && m == "GET") { ++s.exportReads; return say(200, "[]"); }   // Download my data's other tables
}

std::string Text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace

void TestProfileSettings(const fs::path& tmp) {
    RUN_SUITE("profile, settings and achievements: every profile field, public profiles, privacy, blocks, security, data, achievements (fake server)");
    const fs::path data = tmp / "profile", config = data / "config";
    fs::create_directories(data);
    std::ofstream(data / "account_server.txt") << "https://fake.supabase.test\n";
    std::ofstream(data / "account_apikey.txt") << "anon-key\n";
    okay_account* a = okay_account_open(data.string().c_str(), config.string().c_str());
    CHECK(a != nullptr);
    if (!a) return;
    Server srv;
    CHECK(okay_account_set_http(a, &Answer, &srv) == OKAY_OK);
    okay_person_info person{};
    CHECK(okay_account_person_open(a, "u-sam", 0) == OKAY_ERR_REFUSED);   // signed out
    okay_privacy_info priv{};
    CHECK(okay_account_privacy(a, &priv) == OKAY_ERR_REFUSED && priv.dm_from == 0 && priv.calls_from == 1);   // the defaults
    CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);

    // Every field of the launcher's Account page, read and saved; only the fields given are sent.
    okay_profile_info p{};
    CHECK(okay_account_profile(a, &p) == OKAY_OK);
    CHECK(std::string(p.status) == "Busy" && std::string(p.favorite_game) == "Moss" && std::string(p.location) == "Oslo" && p.accent == 3);
    CHECK(std::string(p.friend_code) == "MAYA42" && std::string(p.display_name) == "Maya");
    okay_profile_info c{};
    c.status = "Making a moss game";
    c.location = "Bergen";
    c.accent = 5;
    srv.lastPatch.clear();
    CHECK(okay_account_set_profile(a, &c) == OKAY_OK);
    CHECK(srv.lastPatch.find("\"status\":\"Making a moss game\"") != std::string::npos);
    CHECK(srv.lastPatch.find("\"location\":\"Bergen\"") != std::string::npos && srv.lastPatch.find("\"accent\":5") != std::string::npos);
    CHECK(srv.lastPatch.find("display_name") == std::string::npos && srv.lastPatch.find("favorite_game") == std::string::npos);
    c = okay_profile_info{};
    c.accent = -1;
    srv.lastPatch.clear();
    CHECK(okay_account_set_profile(a, &c) == OKAY_OK && srv.lastPatch.empty());   // nothing given, nothing sent
    CHECK(okay_account_set_profile(a, nullptr) == OKAY_ERR_ARGUMENT);

    // The profile colours are the launcher's table.
    CHECK(okay_profile_color_count() == 7 && std::string(okay_profile_color_name(2)) == "Teal");
    const unsigned teal = okay_profile_color(2);
    CHECK((teal & 0xff) == 46 && ((teal >> 8) & 0xff) == 199 && ((teal >> 16) & 0xff) == 189 && (teal >> 24) == 255);
    CHECK(okay_profile_color(99) == okay_profile_color(6) && std::string(okay_profile_color_name(-3)) == "Classic");

    // Your status: Invisible goes offline, the others tell friends.
    srv.lastPatch.clear();
    CHECK(okay_account_set_online_status(a, 1) == OKAY_OK && srv.lastPatch.find("Away") != std::string::npos);
    CHECK(std::string(okay_online_status_label(2)) == "Invisible" && std::string(okay_online_status_label(42)) == "Online");

    // Somebody's public profile.
    CHECK(okay_account_person_open(a, "nobody", 1) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_person(a, &person) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_person_open(a, "sam", 1) == OKAY_OK);
    CHECK(okay_account_person(a, &person) == OKAY_OK);
    CHECK(std::string(person.id) == "u-sam" && std::string(person.display_name) == "Sam" && std::string(person.status) == "Building a kart game");
    CHECK(person.accent == 2 && person.banner_accent == -1 && person.verified == 1 && person.online == 0 && person.is_me == 0);
    CHECK(person.friends == 3 && person.followers == 5 && person.following == 2 && person.i_follow == 0);
    CHECK(person.achievements_shown == 1 && person.achievement_points == 35 && person.seconds_played == 7200 && person.games_played == 1);
    CHECK(std::string(person.friend_status).empty() && person.member_since > 0);
    CHECK(okay_account_person_achievement_count(a) == 2);
    okay_achievement_info ach{};
    CHECK(okay_account_person_achievement(a, 0, &ach) == OKAY_OK && std::string(ach.label) == "First Victory" && ach.points == 25 && ach.pinned == 1);
    CHECK(okay_account_person_achievement(a, 1, &ach) == OKAY_OK && ach.pinned == 0);
    CHECK(okay_account_person_achievement(a, 2, &ach) == OKAY_ERR_ARGUMENT);
    okay_playtime_info pt{};
    CHECK(okay_account_person_playtime_count(a) == 1 && okay_account_person_playtime(a, 0, &pt) == OKAY_OK && std::string(pt.title) == "Star Arena");
    okay_activity_info act{};
    CHECK(okay_account_person_activity_count(a) == 1 && okay_account_person_activity(a, 0, &act) == OKAY_OK && std::string(act.kind) == "achievement");
    CHECK(okay_account_person_badge_count(a) == 1 && std::string(okay_account_person_badge(a, 0)) == "beta" && std::string(okay_account_person_badge(a, 5)).empty());
    // be friends, take it back, follow and stop
    CHECK(okay_account_person_accept(a) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_person_add_friend(a) == OKAY_OK && okay_account_person(a, &person) == OKAY_OK);
    CHECK(std::string(person.friend_status) == "pending" && person.friend_row == 9 && person.incoming == 0);
    CHECK(okay_account_person_add_friend(a) == OKAY_ERR_REFUSED);
    CHECK(okay_account_person_unfriend(a) == OKAY_OK && std::string(okay_account_message(a)) == "Request taken back.");
    CHECK(okay_account_person(a, &person) == OKAY_OK && std::string(person.friend_status).empty());
    CHECK(okay_account_person_unfriend(a) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_person_follow(a, 1) == OKAY_OK && okay_account_person(a, &person) == OKAY_OK && person.i_follow == 1 && person.followers == 6);
    CHECK(okay_account_person_follow(a, 0) == OKAY_OK && okay_account_person(a, &person) == OKAY_OK && person.i_follow == 0);

    // Your own profile marks your pins on your achievements; pinning sends the ids and keeps the games and banner.
#if defined(_WIN32)
    _putenv_s("HOME", (tmp / "home").string().c_str());
    _putenv_s("LOCALAPPDATA", (tmp / "home").string().c_str());
#else
    setenv("HOME", (tmp / "home").string().c_str(), 1);
#endif
    CHECK(okay_achievements_refresh() == 0 && okay_achievement_count() == 0 && okay_achievement_level() == 1);
    CHECK(okay_achievement_unlock("night_owl", "Night Owl", 40) == 1 && okay_achievement_unlock("night_owl", "Again", 5) == 0);
    CHECK(okay_achievement_unlock("first_win", "First Victory +25", 0) == 1 && okay_achievement_unlock("", "x", 1) == OKAY_ERR_ARGUMENT);
    CHECK(okay_achievements_refresh() == 2 && okay_achievement_points() == 65);
    CHECK(okay_achievement_level() == 2);   // 50 points for level 2, then 75 more for level 3
    CHECK(okay_achievement_level_progress() > 0.19f && okay_achievement_level_progress() < 0.21f);
    CHECK(okay_account_person_open(a, "u-me", 0) == OKAY_OK && okay_account_person(a, &person) == OKAY_OK && person.is_me == 1);
    CHECK(okay_achievements_refresh() == 2);
    int pinned = 0;
    for (int i = 0; i < okay_achievement_count(); ++i)
        if (okay_achievement(i, &ach) == OKAY_OK && ach.pinned) { ++pinned; CHECK(std::string(ach.id) == "night_owl"); }
    CHECK(pinned == 1);
    const char* pins[] = {"first_win", "night_owl"};
    srv.lastPatch.clear();
    CHECK(okay_account_set_showcase(a, pins, 2) == OKAY_OK);
    CHECK(srv.lastPatch.find("\"showcase_achievements\":[\"first_win\",\"night_owl\"]") != std::string::npos);
    CHECK(srv.lastPatch.find("\"showcase_games\":[4]") != std::string::npos && srv.lastPatch.find("\"banner_accent\":1") != std::string::npos);
    CHECK(okay_achievement(1, &ach) == OKAY_OK && ach.pinned == 1);
    const char* seven[] = {"a", "b", "c", "d", "e", "f", "g"};
    CHECK(okay_account_set_showcase(a, seven, 7) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_achievements_sync(a) == OKAY_OK);

    // The games and banner on my profile, and my links: saved on their own, each keeping the rest.
    CHECK(okay_account_person_showcase_game_count(a) == 1 && okay_account_person_showcase_game(a, 0) == 4 && okay_account_person_showcase_game(a, 1) == 0);
    const int64_t picks[] = {7, 4, 7, 9};
    srv.lastPatch.clear();
    CHECK(okay_account_set_showcase_games(a, picks, 4) == OKAY_OK);
    CHECK(srv.lastPatch.find("\"showcase_games\":[7,4,9]") != std::string::npos);   // a repeat is dropped, the order kept
    CHECK(srv.lastPatch.find("\"showcase_achievements\":[\"first_win\",\"night_owl\"]") != std::string::npos && srv.lastPatch.find("\"banner_accent\":1") != std::string::npos);
    const int64_t five[] = {1, 2, 3, 4, 5};
    CHECK(okay_account_set_showcase_games(a, five, 5) == OKAY_ERR_ARGUMENT);
    srv.lastPatch.clear();
    CHECK(okay_account_set_banner(a, 5) == OKAY_OK && srv.lastPatch.find("\"banner_accent\":5") != std::string::npos);
    CHECK(srv.lastPatch.find("\"showcase_games\":[7,4,9]") != std::string::npos);
    srv.lastPatch.clear();
    CHECK(okay_account_set_banner(a, -1) == OKAY_OK && srv.lastPatch.find("\"banner_accent\":null") != std::string::npos);
    const char* lk[] = {"x", "website", "tiktok"};
    const char* lv[] = {"maya_makes", "https://maya.example/", ""};
    srv.lastPatch.clear();
    CHECK(okay_account_set_social_links(a, lk, lv, 3) == OKAY_OK);
    CHECK(srv.lastPatch.find("{\"social_links\":{\"x\":\"maya_makes\",\"website\":\"https://maya.example/\"}}") != std::string::npos);
    CHECK(okay_account_person_social_count(a) == 2);
    const char *sk = nullptr, *sv = nullptr;
    CHECK(okay_account_person_social(a, 1, &sk, &sv) == OKAY_OK && std::string(sk) == "website" && std::string(sv) == "https://maya.example/");
    CHECK(okay_account_person_social(a, 2, &sk, &sv) == OKAY_ERR_ARGUMENT);

    // Privacy: read from the account, saved to it, and a server without blocks.sql says so.
    CHECK(okay_account_privacy(a, &priv) == OKAY_OK && priv.support == 1);
    CHECK(priv.dm_from == 1 && priv.profile_visibility == 0 && priv.online_visibility == 2 && priv.friend_requests == 0 && priv.calls_from == 1);
    priv.friend_requests = 1;   // only everyone or nobody: 1 is read as everyone
    priv.profile_visibility = 1;
    CHECK(okay_account_set_privacy(a, &priv) == OKAY_OK);
    CHECK(srv.lastPrivacy.find("\"profile_visibility\":\"friends\"") != std::string::npos &&
          srv.lastPrivacy.find("\"friend_requests\":\"everyone\"") != std::string::npos);
    srv.privacyMissing = true;
    CHECK(okay_account_privacy(a, &priv) == OKAY_OK && priv.support == 2 && priv.dm_from == 0);
    CHECK(okay_account_set_privacy(a, &priv) == OKAY_ERR && std::string(okay_account_message(a)).find("blocks.sql") != std::string::npos);
    srv.privacyMissing = false;

    // The block list.
    CHECK(okay_account_blocked_count(a) == 1);
    okay_blocked_info bl{};
    CHECK(okay_account_blocked(a, 0, &bl) == OKAY_OK && std::string(bl.id) == "u-bob" && std::string(bl.name) == "bob");
    CHECK(okay_account_blocked(a, 1, &bl) == OKAY_ERR_ARGUMENT);

    // Sign-in and security.
    CHECK(okay_account_change_password(a, "short") == OKAY_ERR && srv.lastUser.empty());
    CHECK(okay_account_change_password(a, "a-new-pw-7") == OKAY_OK && srv.lastUser.find("a-new-pw-7") != std::string::npos);
    CHECK(okay_account_change_email(a, "not an email") == OKAY_ERR);
    CHECK(okay_account_change_email(a, "maya.new@example.com") == OKAY_OK && srv.lastUser.find("maya.new@example.com") != std::string::npos);
    CHECK(okay_account_change_username(a, "mayabuilds") == OKAY_OK && std::string(okay_account_username(a)) == "mayabuilds");

    // Download my data: one file in the exports folder with every part read.
    const fs::path out = tmp / "exports";
    CHECK(okay_account_export_data(a, out.string().c_str()) == OKAY_OK);
    CHECK(std::string(okay_account_message(a)).find(out.string()) != std::string::npos && srv.exportReads > 10);
    bool wrote = false;
    for (const auto& e : fs::directory_iterator(out)) {
        wrote = e.path().filename().string().rfind("okayspace-data-mayabuilds-", 0) == 0;
        CHECK(Text(e.path()).find("\"format\": \"okayspace-data-export\"") != std::string::npos);
    }
    CHECK(wrote);

    // Appearance: the designs by name, dark, bigger text, reduced motion; back to the defaults afterwards.
    CHECK(okay_ui_design_count() > 1 && std::string(okay_ui_design_name(0)).size() > 0 && std::string(okay_ui_design_name(-1)).empty());
    okay_appearance_info ap{}, was{};
    CHECK(okay_ui_appearance(&was) == OKAY_OK);
    const std::string wasDesign = was.design;
    ap.design = okay_ui_design_name(1);
    ap.scheme = 1;
    ap.text_size = 1.15f;
    ap.reduce_motion = 1;
    CHECK(okay_ui_set_appearance(&ap) == OKAY_OK);
    okay_appearance_info now{};
    CHECK(okay_ui_appearance(&now) == OKAY_OK && std::string(now.design) == okay_ui_design_name(1) && now.scheme == 1 && now.reduce_motion == 1);
    CHECK(now.text_size > 1.14f && now.text_size < 1.16f);
    ap.design = "No Such Design";
    CHECK(okay_ui_set_appearance(&ap) == OKAY_ERR_NOT_FOUND);
    ap.design = nullptr;
    ap.text_size = 9.0f;   // clamped
    CHECK(okay_ui_set_appearance(&ap) == OKAY_OK && okay_ui_appearance(&now) == OKAY_OK && now.text_size < 1.31f);
    was.design = wasDesign.c_str();
    CHECK(okay_ui_set_appearance(&was) == OKAY_OK);

    // A desktop asks nobody: notifications are allowed (asking answers at once), and it has no app settings page to open.
    CHECK(okay_ui_notification_permission() == 1 && okay_ui_request_notification_permission() == 1);
    CHECK(okay_ui_notification_permission() == 1 && okay_ui_open_app_settings() == 0);
    okay_account_close(a);
}
