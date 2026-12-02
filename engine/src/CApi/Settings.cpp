// Engine C interface, account and app settings (okay/CApi/okay.h): who can reach you (okay::BlockList's privacy settings, the
// launcher's Settings > Privacy & Safety), the people you blocked, changing the password, email and username
// (okay::account::AccountService, the launcher's Account page), Download my data (okay::account::data::BuildExport), the
// appearance (OkayUI's design and appearance.json, the launcher's Settings > Appearance) and a phone's notification permission
// (okay::mobile). This file only carries their answers across. Our own code; no <mutex>/<thread> (rule 21a).
#include "AccountState.hpp"   // struct okay_account

#include "okay/Core/BuildInfo.hpp"
#include "okay/Platform/Account/AccountData.hpp"
#include "okay/Platform/BlockList.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/UI/OkayUIDesign.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using okay::capi::Fail;
using okay::capi::Guard;

namespace {

int Reach(int v, bool twoWay) {
    if (twoWay) return v == 2 ? 2 : 0;
    return v < 0 || v > 2 ? 0 : v;
}

std::string g_designName;   // okay_ui_appearance's string (valid until its next call)

}  // namespace

extern "C" {

const char* okay_engine_version(void) { return okay::BuildInfo::Version(); }

int okay_account_privacy(okay_account* a, okay_privacy_info* out) {
    return Guard([&] {
        if (!a || !out) return Fail(OKAY_ERR_ARGUMENT, "null account or out");
        const okay::privacy::Settings def;
        okay::privacy::Settings s = def;
        out->support = 0;
        int code = OKAY_OK;
        if (!a->svc->IsLoggedIn()) {
            code = a->Say(OKAY_ERR_REFUSED, "Sign in to keep privacy settings on your account.");
        } else {
            okay::BlockList bl(*a->svc);
            bool found = false;
            const okay::BlockList::Outcome o = bl.FetchSettings(s, found);
            if (!found) s = def;
            out->support = o.ok ? 1 : o.missing ? 2 : 0;
            if (!o.ok) code = a->Say(o.missing ? (int)OKAY_OK : (int)OKAY_ERR, o.message);
        }
        out->dm_from = s.dmFrom; out->profile_visibility = s.profileVis; out->online_visibility = s.onlineVis;
        out->friend_requests = s.friendRequests; out->calls_from = s.callsFrom;
        return code;
    });
}

int okay_account_set_privacy(okay_account* a, const okay_privacy_info* in) {
    return Guard([&] {
        if (!a || !in) return Fail(OKAY_ERR_ARGUMENT, "null account or settings");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in to keep privacy settings on your account.");
        okay::privacy::Settings s;
        s.dmFrom = Reach(in->dm_from, false); s.profileVis = Reach(in->profile_visibility, false);
        s.onlineVis = Reach(in->online_visibility, false); s.friendRequests = Reach(in->friend_requests, true);
        s.callsFrom = Reach(in->calls_from, false);
        const okay::BlockList::Outcome o = okay::BlockList(*a->svc).SaveSettings(s);
        if (!o.ok) return a->Say(OKAY_ERR, o.message);
        return a->Say(OKAY_OK, "Saved to your account. The server enforces it.");
    });
}

int okay_account_blocked_count(okay_account* a) {
    if (!a) return 0;
    okay_account_is_blocked(a, "");   // reads the block list once per sign-in (Social.cpp)
    a->blockedView.clear();
    for (const std::string& id : a->blocked) {
        auto n = a->blockedNames.find(id);
        a->blockedView.emplace_back(id, n == a->blockedNames.end() ? std::string() : n->second);
    }
    return (int)a->blockedView.size();
}
int okay_account_blocked(okay_account* a, int index, okay_blocked_info* out) {
    if (!a || !out || index < 0 || index >= (int)a->blockedView.size()) return Fail(OKAY_ERR_ARGUMENT, "no such person");
    out->id = a->blockedView[(std::size_t)index].first.c_str();
    out->name = a->blockedView[(std::size_t)index].second.c_str();
    return OKAY_OK;
}

int okay_account_change_password(okay_account* a, const char* pw) {
    return Guard([&] {
        if (!a || !pw) return Fail(OKAY_ERR_ARGUMENT, "null account or password");
        const okay::account::Result r = a->svc->ChangePassword(pw);
        return r.ok ? a->Say(OKAY_OK, "Password changed.") : a->Say(OKAY_ERR, r.error);
    });
}
int okay_account_change_email(okay_account* a, const char* email) {
    return Guard([&] {
        if (!a || !email) return Fail(OKAY_ERR_ARGUMENT, "null account or email");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const okay::account::Result r = a->svc->ChangeEmail(email);
        return r.ok ? a->Say(OKAY_OK, "Check " + std::string(email) + " for a link to confirm the new address.") : a->Say(OKAY_ERR, r.error);
    });
}
int okay_account_change_username(okay_account* a, const char* name) {
    return Guard([&] {
        if (!a || !name) return Fail(OKAY_ERR_ARGUMENT, "null account or username");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        const okay::account::Result r = a->svc->ChangeUsername(name);
        a->Changed();
        return r.ok ? a->Say(OKAY_OK, "Your username is now " + a->username + ".") : a->Say(OKAY_ERR, r.error);
    });
}

int okay_account_export_data(okay_account* a, const char* folder) {
    return Guard([&] {
        if (!a) return Fail(OKAY_ERR_ARGUMENT, "null account");
        if (!a->svc->IsLoggedIn()) return a->Say(OKAY_ERR_REFUSED, "Sign in first.");
        namespace data = okay::account::data;
        const std::time_t now = std::time(nullptr);
        const data::ExportResult r = data::BuildExport(a->svc->UserId(), a->username, now,
                                                       [&](const std::string& path) { return a->svc->Api(path); });
        if (!r.ok) return a->Say(OKAY_ERR, r.error);
        const fs::path dir = folder && *folder ? fs::u8path(folder) : a->dir / "exports";
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path file = dir / ("okayspace-data-" + a->username + "-" + data::IsoUtc(now).substr(0, 10) + ".json");
        {
            std::ofstream f(file, std::ios::binary | std::ios::trunc);
            if (!(f << r.json)) return a->Say(OKAY_ERR, "The file could not be written in " + dir.u8string() + ".");
        }
        std::string m = "Saved " + std::to_string(r.rows) + " rows from " + std::to_string(r.sections) + " parts of your account to " +
                        file.u8string() + ".";
        if (r.failed) m += " " + std::to_string(r.failed) + " parts could not be read (they are listed in the file).";
        return a->Say(OKAY_OK, m);
    });
}

int okay_ui_design_count(void) { return OkayUI::design::DesignCount(); }
const char* okay_ui_design_name(int index) {
    if (index < 0 || index >= OkayUI::design::DesignCount()) return "";
    return OkayUI::design::DesignAt(index).name;
}
int okay_ui_appearance(okay_appearance_info* out) {
    if (!out) return Fail(OKAY_ERR_ARGUMENT, "null out");
    const OkayUI::design::Options& o = OkayUI::design::Current();
    g_designName = OkayUI::design::DesignAt(OkayUI::design::DesignIndexOf(o)).name;
    out->design = g_designName.c_str();
    out->scheme = (int)o.scheme;
    out->text_size = o.textSize;
    out->reduce_motion = o.reduceMotion ? 1 : 0;
    return OKAY_OK;
}
int okay_ui_set_appearance(const okay_appearance_info* in) {
    return Guard([&] {
        if (!in) return Fail(OKAY_ERR_ARGUMENT, "null appearance");
        OkayUI::design::Options o = OkayUI::design::Current();
        if (in->design && *in->design) {
            if (OkayUI::design::FindDesign(in->design) < 0) return Fail(OKAY_ERR_NOT_FOUND, std::string("no design called ") + in->design);
            std::snprintf(o.design, sizeof o.design, "%s", in->design);
        }
        o.scheme = (OkayUI::design::Scheme)std::clamp(in->scheme, 0, 2);
        o.textSize = in->text_size;
        o.reduceMotion = in->reduce_motion != 0;
        OkayUI::design::Sanitize(o);
        OkayUI::design::Set(o);
        OkayUI::design::SaveUserFile();   // every program that follows appearance.json picks it up
        return (int)OKAY_OK;
    });
}

int okay_ui_notification_permission(void) {
    return (int)okay::mobile::GetPermission(okay::mobile::Permission::Notifications);
}
int okay_ui_request_notification_permission(void) {
    return okay::mobile::RequestPermission(okay::mobile::Permission::Notifications) ? 1 : 0;
}
int okay_ui_open_app_settings(void) { return okay::mobile::OpenAppSettings() ? 1 : 0; }

}  // extern "C"
