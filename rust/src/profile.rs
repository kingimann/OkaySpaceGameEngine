//! Profiles, account settings and achievements through the Engine C interface (okay_account_person_*, okay_account_privacy,
//! okay_achievement*, okay_ui_appearance ... in okay.h; engine/src/CApi/Profile.cpp, Settings.cpp, Achievements.cpp): somebody's
//! public profile and what you can do there, your online status, who can reach you, the people you blocked, a new password,
//! email or username, Download my data, your achievements with their points and level, the profile colours, the appearance and
//! a phone's notification permission. Every call is the C++ code the launcher uses; this file only carries values across.
//! Its own declarations of the C calls (the rest are in [`crate::ffi`]), from the C header.

use crate::account::opt;
use crate::launcher::{list, zeroed_default};
use crate::{check, cstr, text, Account, Result, Rgba};
use std::os::raw::{c_char, c_int};
use std::path::Path;

#[allow(non_camel_case_types)]
mod c {
    use crate::ffi::okay_account;
    use std::os::raw::{c_char, c_int};

    #[repr(C)]
    pub struct okay_person_info {
        pub id: *const c_char,
        pub username: *const c_char,
        pub display_name: *const c_char,
        pub avatar_url: *const c_char,
        pub bio: *const c_char,
        pub status: *const c_char,
        pub favorite_game: *const c_char,
        pub location: *const c_char,
        pub playing: *const c_char,
        pub friend_status: *const c_char,
        pub friend_row: i64,
        pub last_seen: i64,
        pub member_since: i64,
        pub seconds_played: i64,
        pub accent: c_int,
        pub banner_accent: c_int,
        pub online: c_int,
        pub verified: c_int,
        pub is_me: c_int,
        pub incoming: c_int,
        pub friends: c_int,
        pub followers: c_int,
        pub following: c_int,
        pub i_follow: c_int,
        pub follows_me: c_int,
        pub achievements_shown: c_int,
        pub achievement_points: c_int,
        pub games_played: c_int,
    }
    #[repr(C)]
    pub struct okay_achievement_info {
        pub id: *const c_char,
        pub label: *const c_char,
        pub when: i64,
        pub points: c_int,
        pub pinned: c_int,
    }
    #[repr(C)]
    pub struct okay_playtime_info {
        pub key: *const c_char,
        pub title: *const c_char,
        pub seconds: i64,
        pub last_played: i64,
    }
    #[repr(C)]
    pub struct okay_activity_info {
        pub kind: *const c_char,
        pub detail: *const c_char,
        pub when: i64,
    }
    #[repr(C)]
    pub struct okay_privacy_info {
        pub dm_from: c_int,
        pub profile_visibility: c_int,
        pub online_visibility: c_int,
        pub friend_requests: c_int,
        pub calls_from: c_int,
        pub support: c_int,
    }
    #[repr(C)]
    pub struct okay_blocked_info {
        pub id: *const c_char,
        pub name: *const c_char,
    }
    #[repr(C)]
    pub struct okay_appearance_info {
        pub design: *const c_char,
        pub scheme: c_int,
        pub text_size: f32,
        pub reduce_motion: c_int,
    }

    extern "C" {
        pub fn okay_profile_color_count() -> c_int;
        pub fn okay_profile_color_name(index: c_int) -> *const c_char;
        pub fn okay_profile_color(index: c_int) -> u32;
        pub fn okay_account_set_online_status(a: *mut okay_account, status: c_int) -> c_int;
        pub fn okay_online_status_label(status: c_int) -> *const c_char;
        pub fn okay_account_person_open(a: *mut okay_account, who: *const c_char, by_username: c_int) -> c_int;
        pub fn okay_account_person(a: *mut okay_account, out: *mut okay_person_info) -> c_int;
        pub fn okay_account_person_achievement_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_achievement(a: *mut okay_account, i: c_int, out: *mut okay_achievement_info) -> c_int;
        pub fn okay_account_person_playtime_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_playtime(a: *mut okay_account, i: c_int, out: *mut okay_playtime_info) -> c_int;
        pub fn okay_account_person_activity_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_activity(a: *mut okay_account, i: c_int, out: *mut okay_activity_info) -> c_int;
        pub fn okay_account_person_badge_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_badge(a: *mut okay_account, i: c_int) -> *const c_char;
        pub fn okay_account_person_add_friend(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_accept(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_unfriend(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_follow(a: *mut okay_account, follow: c_int) -> c_int;
        pub fn okay_account_set_showcase(a: *mut okay_account, ids: *const *const c_char, count: c_int) -> c_int;
        pub fn okay_account_achievements_sync(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_social_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_social(a: *mut okay_account, i: c_int, key: *mut *const c_char, value: *mut *const c_char) -> c_int;
        pub fn okay_account_set_social_links(
            a: *mut okay_account,
            keys: *const *const c_char,
            values: *const *const c_char,
            count: c_int,
        ) -> c_int;
        pub fn okay_account_person_showcase_game_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_person_showcase_game(a: *mut okay_account, i: c_int) -> i64;
        pub fn okay_account_set_showcase_games(a: *mut okay_account, ids: *const i64, count: c_int) -> c_int;
        pub fn okay_account_set_banner(a: *mut okay_account, colour: c_int) -> c_int;
        pub fn okay_account_privacy(a: *mut okay_account, out: *mut okay_privacy_info) -> c_int;
        pub fn okay_account_set_privacy(a: *mut okay_account, p: *const okay_privacy_info) -> c_int;
        pub fn okay_account_blocked_count(a: *mut okay_account) -> c_int;
        pub fn okay_account_blocked(a: *mut okay_account, i: c_int, out: *mut okay_blocked_info) -> c_int;
        pub fn okay_account_change_password(a: *mut okay_account, pw: *const c_char) -> c_int;
        pub fn okay_account_change_email(a: *mut okay_account, email: *const c_char) -> c_int;
        pub fn okay_account_change_username(a: *mut okay_account, name: *const c_char) -> c_int;
        pub fn okay_account_export_data(a: *mut okay_account, folder: *const c_char) -> c_int;
        pub fn okay_achievements_refresh() -> c_int;
        pub fn okay_achievement_count() -> c_int;
        pub fn okay_achievement(i: c_int, out: *mut okay_achievement_info) -> c_int;
        pub fn okay_achievement_points() -> c_int;
        pub fn okay_achievement_level() -> c_int;
        pub fn okay_achievement_level_progress() -> f32;
        pub fn okay_achievement_unlock(id: *const c_char, label: *const c_char, points: c_int) -> c_int;
        pub fn okay_ui_design_count() -> c_int;
        pub fn okay_ui_design_name(i: c_int) -> *const c_char;
        pub fn okay_ui_appearance(out: *mut okay_appearance_info) -> c_int;
        pub fn okay_ui_set_appearance(p: *const okay_appearance_info) -> c_int;
        pub fn okay_ui_notification_permission() -> c_int;
        pub fn okay_ui_request_notification_permission() -> c_int;
        pub fn okay_ui_open_app_settings() -> c_int;
        pub fn okay_engine_version() -> *const c_char;
    }
}

zeroed_default!(
    c::okay_person_info,
    c::okay_achievement_info,
    c::okay_playtime_info,
    c::okay_activity_info,
    c::okay_privacy_info,
    c::okay_blocked_info,
    c::okay_appearance_info
);

/// An achievement: yours, or one somebody shows on their profile.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UnlockedAchievement {
    pub id: String,
    pub label: String,
    /// Unix seconds it was unlocked.
    pub when: i64,
    pub points: i32,
    /// Pinned to the profile's showcase.
    pub pinned: bool,
}

fn achievement(a: &c::okay_achievement_info) -> UnlockedAchievement {
    UnlockedAchievement { id: text(a.id), label: text(a.label), when: a.when, points: a.points, pinned: a.pinned != 0 }
}

/// Time played in one game.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Playtime {
    pub title: String,
    pub seconds: i64,
    pub last_played: i64,
}

/// One thing somebody did (seen by their friends).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Activity {
    /// "online", "playing", "achievement" or "publish".
    pub kind: String,
    pub detail: String,
    pub when: i64,
}

/// Somebody's public profile and how you two are linked.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Person {
    pub id: String,
    pub username: String,
    pub display_name: String,
    pub avatar_url: String,
    pub bio: String,
    pub status: String,
    pub favorite_game: String,
    pub location: String,
    /// What they are doing now ("" = nothing said).
    pub playing: String,
    /// "" (not friends), "pending" or "accepted".
    pub friend_status: String,
    pub last_seen: i64,
    pub member_since: i64,
    pub seconds_played: i64,
    pub accent: i32,
    /// None = the same as the accent.
    pub banner_accent: Option<i32>,
    pub online: bool,
    pub verified: bool,
    pub is_me: bool,
    /// A request they sent you is waiting.
    pub incoming: bool,
    pub friends: Option<i32>,
    pub followers: Option<i32>,
    pub following: Option<i32>,
    pub i_follow: bool,
    pub follows_me: bool,
    /// The server keeps public achievements.
    pub achievements_shown: bool,
    pub achievement_points: i32,
    pub games_played: i32,
    pub achievements: Vec<UnlockedAchievement>,
    pub playtime: Vec<Playtime>,
    pub activity: Vec<Activity>,
    pub badges: Vec<String>,
    /// Links to other sites, in the order shown: ("x", "maya_makes").
    pub socials: Vec<(String, String)>,
    /// Marketplace listing ids of the games shown on the profile, in order.
    pub showcase_games: Vec<i64>,
}

/// Who may do something: everyone, friends only, nobody (the privacy settings' three answers).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum Reach {
    #[default]
    Everyone,
    Friends,
    Nobody,
}

impl Reach {
    pub const ALL: [Reach; 3] = [Reach::Everyone, Reach::Friends, Reach::Nobody];
    pub fn label(self) -> &'static str {
        match self {
            Reach::Everyone => "Everyone",
            Reach::Friends => "Friends only",
            Reach::Nobody => "Nobody",
        }
    }
    fn from_c(v: c_int) -> Reach {
        match v {
            1 => Reach::Friends,
            2 => Reach::Nobody,
            _ => Reach::Everyone,
        }
    }
    fn to_c(self) -> c_int {
        self as c_int
    }
}

/// Who can reach you and what others see, kept on the account (blocks.sql's privacy_settings).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Privacy {
    pub messages: Reach,
    pub profile_details: Reach,
    pub online_time: Reach,
    /// Everyone or Nobody only.
    pub friend_requests: Reach,
    pub calls: Reach,
    /// Some(true) kept on the account, Some(false) the server is not set up for it (blocks.sql), None not known.
    pub saved_on_account: Option<bool>,
}

impl Default for Privacy {
    fn default() -> Self {
        Privacy {
            messages: Reach::Everyone,
            profile_details: Reach::Everyone,
            online_time: Reach::Everyone,
            friend_requests: Reach::Everyone,
            calls: Reach::Friends,
            saved_on_account: None,
        }
    }
}

/// Somebody you blocked.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Blocked {
    pub id: String,
    /// The name saved with the block ("" when none).
    pub name: String,
}

impl Account {
    /// Your own status for friends: 0 Online, 1 Away, 2 Invisible (offline to everyone), 3 Do not disturb.
    pub fn set_online_status(&mut self, status: i32) -> Result<()> {
        check(unsafe { c::okay_account_set_online_status(self.ptr, status) })
    }
    /// Read somebody's public profile by account id, or by username (a forum author).
    pub fn open_person(&mut self, who: &str, by_username: bool) -> Result<Person> {
        let w = cstr(who);
        check(unsafe { c::okay_account_person_open(self.ptr, w.as_ptr(), by_username as c_int) })?;
        self.person()
    }
    /// The profile [`Account::open_person`] read (again after an action).
    pub fn person(&self) -> Result<Person> {
        let p = self.ptr;
        let mut i = c::okay_person_info::default();
        check(unsafe { c::okay_account_person(p, &mut i) })?;
        let some = |v: c_int| if v < 0 { None } else { Some(v) };
        Ok(Person {
            id: text(i.id),
            username: text(i.username),
            display_name: text(i.display_name),
            avatar_url: text(i.avatar_url),
            bio: text(i.bio),
            status: text(i.status),
            favorite_game: text(i.favorite_game),
            location: text(i.location),
            playing: text(i.playing),
            friend_status: text(i.friend_status),
            last_seen: i.last_seen,
            member_since: i.member_since,
            seconds_played: i.seconds_played,
            accent: i.accent,
            banner_accent: some(i.banner_accent),
            online: i.online != 0,
            verified: i.verified != 0,
            is_me: i.is_me != 0,
            incoming: i.incoming != 0,
            friends: some(i.friends),
            followers: some(i.followers),
            following: some(i.following),
            i_follow: i.i_follow != 0,
            follows_me: i.follows_me != 0,
            achievements_shown: i.achievements_shown != 0,
            achievement_points: i.achievement_points,
            games_played: i.games_played,
            achievements: list(
                unsafe { c::okay_account_person_achievement_count(p) },
                |n, out: &mut c::okay_achievement_info| unsafe { c::okay_account_person_achievement(p, n, out) },
                achievement,
            ),
            playtime: list(
                unsafe { c::okay_account_person_playtime_count(p) },
                |n, out: &mut c::okay_playtime_info| unsafe { c::okay_account_person_playtime(p, n, out) },
                |t| Playtime { title: text(t.title), seconds: t.seconds, last_played: t.last_played },
            ),
            activity: list(
                unsafe { c::okay_account_person_activity_count(p) },
                |n, out: &mut c::okay_activity_info| unsafe { c::okay_account_person_activity(p, n, out) },
                |e| Activity { kind: text(e.kind), detail: text(e.detail), when: e.when },
            ),
            badges: (0..unsafe { c::okay_account_person_badge_count(p) })
                .map(|n| text(unsafe { c::okay_account_person_badge(p, n) }))
                .collect(),
            socials: (0..unsafe { c::okay_account_person_social_count(p) })
                .filter_map(|n| {
                    let (mut k, mut v): (*const c_char, *const c_char) = (std::ptr::null(), std::ptr::null());
                    (unsafe { c::okay_account_person_social(p, n, &mut k, &mut v) } == 0).then(|| (text(k), text(v)))
                })
                .collect(),
            showcase_games: (0..unsafe { c::okay_account_person_showcase_game_count(p) })
                .map(|n| unsafe { c::okay_account_person_showcase_game(p, n) })
                .collect(),
        })
    }
    /// Ask the person open to be friends.
    pub fn person_add_friend(&mut self) -> Result<()> {
        check(unsafe { c::okay_account_person_add_friend(self.ptr) })
    }
    /// Accept their request.
    pub fn person_accept(&mut self) -> Result<()> {
        check(unsafe { c::okay_account_person_accept(self.ptr) })
    }
    /// Remove the friendship, or take back a request.
    pub fn person_unfriend(&mut self) -> Result<()> {
        check(unsafe { c::okay_account_person_unfriend(self.ptr) })
    }
    pub fn person_follow(&mut self, follow: bool) -> Result<()> {
        check(unsafe { c::okay_account_person_follow(self.ptr, follow as c_int) })
    }
    /// Pin achievements (at most 6) to your profile.
    pub fn set_showcase(&mut self, ids: &[String]) -> Result<()> {
        let owned: Vec<_> = ids.iter().map(|s| cstr(s)).collect();
        let ptrs: Vec<*const c_char> = owned.iter().map(|s| s.as_ptr()).collect();
        check(unsafe { c::okay_account_set_showcase(self.ptr, ptrs.as_ptr(), ptrs.len() as c_int) })
    }
    /// Save your links to other sites (at most 12, already tidied by the caller).
    pub fn set_social_links(&mut self, links: &[(String, String)]) -> Result<()> {
        let k: Vec<_> = links.iter().map(|l| cstr(&l.0)).collect();
        let v: Vec<_> = links.iter().map(|l| cstr(&l.1)).collect();
        let kp: Vec<*const c_char> = k.iter().map(|s| s.as_ptr()).collect();
        let vp: Vec<*const c_char> = v.iter().map(|s| s.as_ptr()).collect();
        check(unsafe { c::okay_account_set_social_links(self.ptr, kp.as_ptr(), vp.as_ptr(), kp.len() as c_int) })
    }
    /// Show these of your games (Marketplace listing ids, at most 4, in order) on your profile.
    pub fn set_showcase_games(&mut self, ids: &[i64]) -> Result<()> {
        check(unsafe { c::okay_account_set_showcase_games(self.ptr, ids.as_ptr(), ids.len() as c_int) })
    }
    /// The banner colour (a profile colour's number), or None to follow the profile colour.
    pub fn set_banner(&mut self, colour: Option<i32>) -> Result<()> {
        check(unsafe { c::okay_account_set_banner(self.ptr, colour.unwrap_or(-1)) })
    }
    /// Copy your achievements on this device to your public profile.
    pub fn sync_achievements(&mut self) -> Result<()> {
        check(unsafe { c::okay_account_achievements_sync(self.ptr) })
    }
    /// Your privacy settings (the defaults when signed out or the server is not set up; [`Account::message`] says why).
    pub fn privacy(&mut self) -> Privacy {
        let mut i = c::okay_privacy_info::default();
        unsafe { c::okay_account_privacy(self.ptr, &mut i) };
        Privacy {
            messages: Reach::from_c(i.dm_from),
            profile_details: Reach::from_c(i.profile_visibility),
            online_time: Reach::from_c(i.online_visibility),
            friend_requests: Reach::from_c(i.friend_requests),
            calls: Reach::from_c(i.calls_from),
            saved_on_account: match i.support {
                1 => Some(true),
                2 => Some(false),
                _ => None,
            },
        }
    }
    pub fn set_privacy(&mut self, p: &Privacy) -> Result<()> {
        let i = c::okay_privacy_info {
            dm_from: p.messages.to_c(),
            profile_visibility: p.profile_details.to_c(),
            online_visibility: p.online_time.to_c(),
            friend_requests: p.friend_requests.to_c(),
            calls_from: p.calls.to_c(),
            support: 0,
        };
        check(unsafe { c::okay_account_set_privacy(self.ptr, &i) })
    }
    /// The people you blocked.
    pub fn blocked(&mut self) -> Vec<Blocked> {
        let p = self.ptr;
        list(
            unsafe { c::okay_account_blocked_count(p) },
            |n, out: &mut c::okay_blocked_info| unsafe { c::okay_account_blocked(p, n, out) },
            |b| Blocked { id: text(b.id), name: text(b.name) },
        )
    }
    pub fn change_password(&mut self, new_password: &str) -> Result<()> {
        let v = cstr(new_password);
        check(unsafe { c::okay_account_change_password(self.ptr, v.as_ptr()) })
    }
    /// A confirmation link goes to the new address first.
    pub fn change_email(&mut self, new_email: &str) -> Result<()> {
        let v = cstr(new_email);
        check(unsafe { c::okay_account_change_email(self.ptr, v.as_ptr()) })
    }
    pub fn change_username(&mut self, new_username: &str) -> Result<()> {
        let v = cstr(new_username);
        check(unsafe { c::okay_account_change_username(self.ptr, v.as_ptr()) })
    }
    /// Download my data into `folder` (None = the data folder's exports); [`Account::message`] says where.
    pub fn export_data(&mut self, folder: Option<&Path>) -> Result<()> {
        let f = folder.map(|p| cstr(&p.to_string_lossy()));
        check(unsafe { c::okay_account_export_data(self.ptr, opt(f.as_ref())) })
    }
}

/// The profile colours: (name, colour), by the index a profile keeps.
pub fn profile_colors() -> Vec<(String, Rgba)> {
    (0..unsafe { c::okay_profile_color_count() })
        .map(|i| (text(unsafe { c::okay_profile_color_name(i) }), Rgba(unsafe { c::okay_profile_color(i) })))
        .collect()
}

/// The words for a status number (0 Online, 1 Away, 2 Invisible, 3 Do not disturb).
pub fn online_status_label(status: i32) -> String {
    text(unsafe { c::okay_online_status_label(status) })
}

/// Your achievements on this device, read again, with their points and level.
#[derive(Debug, Clone, Default, PartialEq)]
pub struct MyAchievements {
    /// Newest first.
    pub list: Vec<UnlockedAchievement>,
    pub points: i32,
    /// Starts at 1.
    pub level: i32,
    /// The way to the next level, 0..1.
    pub progress: f32,
}

pub fn achievements() -> MyAchievements {
    unsafe { c::okay_achievements_refresh() };
    MyAchievements {
        list: list(
            unsafe { c::okay_achievement_count() },
            |n, out: &mut c::okay_achievement_info| unsafe { c::okay_achievement(n, out) },
            achievement,
        ),
        points: unsafe { c::okay_achievement_points() },
        level: unsafe { c::okay_achievement_level() },
        progress: unsafe { c::okay_achievement_level_progress() },
    }
}

/// Record an unlock as a game does; true the first time.
pub fn unlock_achievement(id: &str, label: &str, points: i32) -> bool {
    let (i, l) = (cstr(id), cstr(label));
    unsafe { c::okay_achievement_unlock(i.as_ptr(), l.as_ptr(), points) == 1 }
}

/// The look every program shares (appearance.json).
#[derive(Debug, Clone, PartialEq)]
pub struct Appearance {
    pub design: String,
    /// 0 like the device, 1 dark, 2 light.
    pub scheme: i32,
    /// 0.85 to 1.3.
    pub text_size: f32,
    pub reduce_motion: bool,
}

pub fn design_names() -> Vec<String> {
    (0..unsafe { c::okay_ui_design_count() }).map(|i| text(unsafe { c::okay_ui_design_name(i) })).collect()
}
pub fn appearance() -> Appearance {
    let mut i = c::okay_appearance_info::default();
    unsafe { c::okay_ui_appearance(&mut i) };
    Appearance { design: text(i.design), scheme: i.scheme, text_size: i.text_size, reduce_motion: i.reduce_motion != 0 }
}
pub fn set_appearance(a: &Appearance) -> Result<()> {
    let d = cstr(&a.design);
    let i = c::okay_appearance_info {
        design: if a.design.is_empty() { std::ptr::null() } else { d.as_ptr() },
        scheme: a.scheme,
        text_size: a.text_size,
        reduce_motion: a.reduce_motion as c_int,
    };
    check(unsafe { c::okay_ui_set_appearance(&i) })
}

/// A phone's notification permission.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Permission {
    NotAsked,
    Allowed,
    Refused,
    RefusedForGood,
    Restricted,
}

pub fn notification_permission() -> Permission {
    match unsafe { c::okay_ui_notification_permission() } {
        1 => Permission::Allowed,
        2 => Permission::Refused,
        3 => Permission::RefusedForGood,
        4 => Permission::Restricted,
        _ => Permission::NotAsked,
    }
}
/// Show the system's question; false when it cannot be asked here.
pub fn request_notification_permission() -> bool {
    unsafe { c::okay_ui_request_notification_permission() == 1 }
}
/// Open this app's page in the phone's settings; false when there is none.
pub fn open_app_settings() -> bool {
    unsafe { c::okay_ui_open_app_settings() == 1 }
}

/// This build's engine version ("2.847.0").
pub fn engine_version() -> String {
    text(unsafe { c::okay_engine_version() })
}
