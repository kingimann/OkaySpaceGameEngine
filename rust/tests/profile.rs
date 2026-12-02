//! Profiles, Settings and Achievements through the engine's account and the launcher's files, against a fake Supabase server
//! (Account::set_http: no request leaves the process): every profile field saved through the app's form, somebody's public
//! profile and being friends and following there, the privacy settings and the block list, a new password, the launcher.cfg
//! switches written under the launcher's names and read back, your achievements with their level, and pins on your profile.
//! With OKAY_SHOT_DIR set, `phone_pictures` draws Profile, Edit profile, a public profile, Settings and its pages and
//! Achievements at iPhone size into that folder. Made-up people only.
mod common;
use common::{turn, TOKEN};
use okay::launcher_app::profile::ProfileForm;
use okay::launcher_app::settings::{Prefs, PRIVACY_SWITCHES};
use okay::{Account, HttpRequest, Reach};
use std::cell::RefCell;
use std::fs;
use std::path::PathBuf;
use std::rc::Rc;

#[derive(Default)]
struct Server {
    friendship: String,
    following: bool,
    privacy: String,
    showcase: String,
    log: Vec<HttpRequest>,
}

fn answer(s: &mut Server, r: &HttpRequest) -> Option<(i32, String)> {
    s.log.push(r.clone());
    let u = r.url.as_str();
    let m = r.method.as_str();
    let ok = |b: &str| Some((200, b.to_string()));
    if u.contains("/auth/v1/token?grant_type=password") {
        return Some((
            200,
            format!("{{\"access_token\":\"{}\",\"refresh_token\":\"r1\",\"user\":{{\"user_metadata\":{{\"username\":\"maya\"}}}}}}", TOKEN),
        ));
    }
    if u.contains("/auth/v1/user") && m == "PUT" {
        return ok("{}");
    }
    if u.contains("/rest/v1/rpc/profile_friend_count") {
        return ok("3");
    }
    if u.contains("/rest/v1/rpc/follow_counts") {
        return ok(if s.following { "[{\"followers\":6,\"following\":2}]" } else { "[{\"followers\":5,\"following\":2}]" });
    }
    if u.contains("/rest/v1/follows") {
        match m {
            "POST" => s.following = true,
            "DELETE" => s.following = false,
            _ => return ok(if s.following { "[{\"follower\":\"u-me\",\"followee\":\"u-sam\"}]" } else { "[]" }),
        }
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/friendships") {
        match m {
            "POST" => s.friendship = "pending".into(),
            "DELETE" => s.friendship.clear(),
            "PATCH" => s.friendship = "accepted".into(),
            _ if s.friendship.is_empty() => return ok("[]"),
            _ => return ok(&format!("[{{\"id\":9,\"status\":\"{}\",\"requester\":\"u-me\",\"addressee\":\"u-sam\"}}]", s.friendship)),
        }
        return Some((201, String::new()));
    }
    if u.contains("/rest/v1/user_achievements") {
        return if m == "GET" {
            ok("[{\"ach_id\":\"first_win\",\"label\":\"First Victory\",\"unlocked_at\":\"2026-11-30T10:00:00Z\",\"points\":25},\
                {\"ach_id\":\"coin_hoarder\",\"label\":\"Coin Hoarder\",\"unlocked_at\":\"2026-11-01T10:00:00Z\",\"points\":10}]")
        } else {
            Some((201, String::new()))
        };
    }
    if u.contains("/rest/v1/user_playtime") {
        return ok("[{\"game_key\":\"star\",\"title\":\"Star Arena\",\"seconds\":45000,\"last_played\":\"2026-11-30T09:00:00Z\"},\
                   {\"game_key\":\"kart\",\"title\":\"Moss Kart\",\"seconds\":9000}]");
    }
    if u.contains("/rest/v1/profile_badges") {
        return ok("[{\"badge\":\"beta\"}]");
    }
    if u.contains("/rest/v1/activity") {
        return ok(
            "[{\"actor_name\":\"sam\",\"kind\":\"achievement\",\"detail\":\"First Victory\",\"created_at\":\"2026-11-30T10:00:00Z\"},\
                   {\"actor_name\":\"sam\",\"kind\":\"publish\",\"detail\":\"Moss Kart\",\"created_at\":\"2026-11-28T10:00:00Z\"}]",
        );
    }
    if u.contains("/rest/v1/privacy_settings") {
        if m == "POST" {
            s.privacy = r.body.clone();
            return Some((201, String::new()));
        }
        return ok("[{\"dm_from\":\"friends\",\"profile_visibility\":\"everyone\",\"online_visibility\":\"everyone\",\"friend_requests\":\"everyone\",\"calls_from\":\"friends\"}]");
    }
    if u.contains("/rest/v1/blocks") {
        return if m == "DELETE" { Some((204, String::new())) } else { ok("[{\"blocked\":\"u-troll\",\"blocked_name\":\"troll\"}]") };
    }
    if u.contains("/rest/v1/profiles") {
        if m == "PATCH" {
            if r.body.contains("showcase_achievements") {
                s.showcase = r.body.clone();
            }
            return Some((204, String::new()));
        }
        if m == "POST" {
            return Some((201, String::new()));
        }
        if u.contains("select=id&") {
            return ok(if u.contains("username=eq.maya") {
                "[{\"id\":\"u-me\"}]"
            } else if u.contains("username=eq.sam") {
                "[{\"id\":\"u-sam\"}]"
            } else {
                "[]"
            });
        }
        if u.contains("id=eq.u-sam") {
            return ok("[{\"id\":\"u-sam\",\"username\":\"sam\",\"display_name\":\"Sam Rivera\",\"bio\":\"Makes racing games with too many ramps.\",\
                       \"accent\":2,\"status\":\"Building a kart game\",\"favorite_game\":\"Star Arena\",\"location\":\"Lisbon\",\"playing\":\"\",\
                       \"last_seen\":\"2026-11-30T09:30:00Z\",\"created_at\":\"2025-05-01T00:00:00Z\",\"showcase_achievements\":[\"first_win\"],\
                       \"showcase_games\":[],\"banner_accent\":null,\"social_links\":{},\"verified\":true}]");
        }
        if u.contains("id=eq.u-me") {
            let pins = if s.showcase.is_empty() { "[\"night_owl\"]".to_string() } else { pins_of(&s.showcase) };
            return ok(&format!(
                "[{{\"id\":\"u-me\",\"username\":\"maya\",\"friend_code\":\"MAYA42\",\"display_name\":\"Maya\",\"bio\":\"Builds small moss games.\",\
                 \"avatar_url\":\"\",\"status\":\"Making a moss game\",\"favorite_game\":\"Moss\",\"location\":\"Oslo\",\"accent\":3,\
                 \"showcase_achievements\":{},\"showcase_games\":[],\"banner_accent\":null}}]",
                pins
            ));
        }
        return ok("[]");
    }
    if m == "GET" && u.contains("/rest/v1/") {
        return ok("[]");
    }
    None
}

fn pins_of(body: &str) -> String {
    let at = body.find("\"showcase_achievements\":").map(|i| i + 24).unwrap_or(0);
    body[at..].split(']').next().map(|s| format!("{}]", s)).unwrap_or_else(|| "[]".into())
}

struct Fixture {
    data: PathBuf,
    config: PathBuf,
    server: Rc<RefCell<Server>>,
    _gone: common::RemoveOnDrop,
}

impl Fixture {
    fn new(tag: &str) -> Fixture {
        let data = common::data_folder("profile", tag);
        Fixture {
            config: data.join("config"),
            server: Rc::new(RefCell::new(Server::default())),
            _gone: common::RemoveOnDrop(data.clone()),
            data,
        }
    }
    fn signed_in(&self) -> Account {
        let s = self.server.clone();
        let mut a = common::open_account(&self.data, &self.config, move |r: &HttpRequest| answer(&mut s.borrow_mut(), r));
        common::sign_in(&mut a);
        a
    }
    fn sent(&self, method: &str, part: &str) -> Vec<HttpRequest> {
        common::sent(&self.server.borrow().log, method, part)
    }
}

/// Achievements live in the per-user folder (HOME on Linux): a folder of the test's own, with three unlocks.
fn sample_achievements(tag: &str) -> PathBuf {
    let home = std::env::temp_dir().join(format!("okay_rust_profile_home_{}_{}", tag, std::process::id()));
    let _ = fs::remove_dir_all(&home);
    fs::create_dir_all(&home).unwrap();
    std::env::set_var("HOME", &home);
    let t = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_secs();
    let lines = format!(
        "first_win|First Victory|{}|25\nnight_owl|Night Owl|{}|40\nspeed|Speed Demon|{}|10\n",
        t - 40 * 86400,
        t - 3 * 86400,
        t - 2 * 3600
    );
    fs::create_dir_all(home.join(".okayspace")).unwrap();
    fs::write(home.join(".okayspace/achievements.txt"), lines).unwrap();
    home
}

#[test]
fn every_profile_field_saves_through_the_form() {
    let _t = turn();
    let fx = Fixture::new("form");
    let mut a = fx.signed_in();
    let mut form = ProfileForm::default();
    assert!(form.load(&mut a), "{}", form.message);
    let p = form.loaded.clone().unwrap();
    assert_eq!((p.status.as_str(), p.favorite_game.as_str(), p.location.as_str(), p.accent), ("Making a moss game", "Moss", "Oslo", 3));
    form.status.set("Testing the moss level");
    form.location.set("Bergen");
    form.accent = 6;
    let before = fx.sent("PATCH", "/rest/v1/profiles").len();
    assert!(form.save(&mut a), "{}", form.message);
    let patches: Vec<String> = fx.sent("PATCH", "/rest/v1/profiles")[before..].iter().map(|r| r.body.clone()).collect();
    assert_eq!(patches.len(), 3, "three fields changed: three requests ({:?})", patches);
    let all = patches.join(" ");
    assert!(
        all.contains("\"status\":\"Testing the moss level\"") && all.contains("\"location\":\"Bergen\"") && all.contains("\"accent\":6")
    );
    assert!(!all.contains("display_name") && !all.contains("favorite_game"));
    assert!(!form.changed());
    assert_eq!(okay::profile_colors().len(), 7);
    assert_eq!(okay::profile_colors()[0].0, "Classic");
}

#[test]
fn a_public_profile_and_what_you_can_do_there() {
    let _t = turn();
    let fx = Fixture::new("person");
    let mut a = fx.signed_in();
    let p = a.open_person("sam", true).expect("sam");
    assert_eq!((p.display_name.as_str(), p.status.as_str(), p.location.as_str()), ("Sam Rivera", "Building a kart game", "Lisbon"));
    assert_eq!((p.friends, p.followers, p.games_played, p.seconds_played), (Some(3), Some(5), 2, 54000));
    assert!(p.verified && !p.is_me && p.friend_status.is_empty() && p.badges == ["beta"]);
    assert_eq!(p.achievements.iter().filter(|x| x.pinned).map(|x| x.id.as_str()).collect::<Vec<_>>(), ["first_win"]);
    assert_eq!(p.activity.len(), 2);
    a.person_add_friend().unwrap();
    assert_eq!(a.person().unwrap().friend_status, "pending");
    a.person_unfriend().unwrap();
    assert!(a.person().unwrap().friend_status.is_empty());
    a.person_follow(true).unwrap();
    let p = a.person().unwrap();
    assert!(p.i_follow && p.followers == Some(6));
    assert!(a.open_person("nobody", true).is_err());
    let me = a.open_person("maya", true).unwrap();
    assert!(me.is_me);
}

#[test]
fn privacy_blocks_and_security() {
    let _t = turn();
    let fx = Fixture::new("privacy");
    let mut a = fx.signed_in();
    let mut p = a.privacy();
    assert_eq!((p.messages, p.calls, p.saved_on_account), (Reach::Friends, Reach::Friends, Some(true)));
    p.online_time = Reach::Nobody;
    a.set_privacy(&p).unwrap();
    assert!(fx.server.borrow().privacy.contains("\"online_visibility\":\"nobody\""));
    let b = a.blocked();
    assert_eq!((b.len(), b[0].name.as_str()), (1, "troll"));
    assert!(a.change_password("short").is_err());
    a.change_password("a-long-new-pw").unwrap();
    assert!(fx.sent("PUT", "/auth/v1/user").last().unwrap().body.contains("a-long-new-pw"));
}

#[test]
fn launcher_cfg_switches_keep_the_launchers_names() {
    let _t = turn();
    let fx = Fixture::new("prefs");
    let mut l = okay::Launcher::open(Some(&fx.data)).unwrap();
    let mut prefs = Prefs::load(|k| l.setting(k));
    assert!(prefs.get("share_presence"));
    let (k, v) = prefs.flip(PRIVACY_SWITCHES[0].key).unwrap();
    l.set_setting(k, v).unwrap();
    l.set_setting("online_status", "3").unwrap();
    let cfg = fs::read_to_string(fx.data.join("launcher.cfg")).unwrap_or_default();
    assert!(cfg.contains("share_presence=0") && cfg.contains("online_status=3"), "{}", cfg);
    let l2 = okay::Launcher::open(Some(&fx.data)).unwrap();
    let back = Prefs::load(|k| l2.setting(k));
    assert!(!back.get("share_presence") && back.online_status == 3);
}

#[test]
fn achievements_level_and_pins() {
    let _t = turn();
    let home = sample_achievements("ach");
    let fx = Fixture::new("ach");
    let mine = okay::achievements();
    assert_eq!(mine.list.iter().map(|x| x.id.as_str()).collect::<Vec<_>>(), ["speed", "night_owl", "first_win"]); // newest first
    assert_eq!((mine.points, mine.level), (75, 2));
    assert!(okay::unlock_achievement("jam", "Jam Survivor", 30));
    assert!(!okay::unlock_achievement("jam", "Jam Survivor", 30));
    assert_eq!(okay::achievements().points, 105);
    let mut a = fx.signed_in();
    a.open_person("maya", true).unwrap(); // your own profile: its pins mark your achievements
    let mine = okay::achievements();
    assert_eq!(mine.list.iter().filter(|x| x.pinned).map(|x| x.id.as_str()).collect::<Vec<_>>(), ["night_owl"]);
    a.set_showcase(&["first_win".to_string(), "night_owl".to_string()]).unwrap();
    assert!(fx.server.borrow().showcase.contains("[\"first_win\",\"night_owl\"]"));
    assert_eq!(okay::achievements().list.iter().filter(|x| x.pinned).count(), 2);
    a.sync_achievements().unwrap();
    assert!(fx.sent("POST", "/rest/v1/user_achievements").last().unwrap().body.contains("\"ach_id\":\"jam\""));
    let _ = fs::remove_dir_all(home);
}

#[test]
fn links_banner_and_games_are_saved_each_on_its_own() {
    let _t = turn();
    let home = sample_achievements("links");
    let fx = Fixture::new("links");
    let mut a = fx.signed_in();
    a.open_person("maya", true).unwrap();
    let links = vec![("x".to_string(), "maya".to_string()), ("website".to_string(), "https://maya.example".to_string())];
    a.set_social_links(&links).unwrap();
    let body = |fx: &Fixture| fx.sent("PATCH", "/rest/v1/profiles").last().unwrap().body.clone();
    assert!(body(&fx).contains("{\"social_links\":{\"x\":\"maya\",\"website\":\"https://maya.example\"}}"));
    assert_eq!(a.person().unwrap().socials, links); // the open profile shows them at once
    a.set_banner(Some(4)).unwrap();
    assert!(body(&fx).contains("\"banner_accent\":4"));
    assert_eq!(a.person().unwrap().banner_accent, Some(4));
    a.set_showcase_games(&[7, 4, 7]).unwrap();
    assert!(body(&fx).contains("\"showcase_games\":[7,4]") && body(&fx).contains("\"banner_accent\":4"));
    assert_eq!(a.person().unwrap().showcase_games, [7, 4]);
    assert!(a.set_showcase_games(&[1, 2, 3, 4, 5]).is_err()); // four at most
    a.set_banner(None).unwrap();
    assert!(body(&fx).contains("\"banner_accent\":null"));
    // another person's page open: saving still changes MY profile, not theirs
    a.open_person("sam", true).unwrap();
    a.set_banner(Some(1)).unwrap();
    assert!(fx.sent("PATCH", "/rest/v1/profiles").last().unwrap().url.contains("u-me"));
    let _ = fs::remove_dir_all(home);
}

#[test]
fn the_edit_form_saves_links_only_when_they_changed() {
    let _t = turn();
    let home = sample_achievements("form");
    let fx = Fixture::new("form");
    let mut a = fx.signed_in();
    let mut form = ProfileForm::default();
    assert!(form.load(&mut a));
    assert!(!form.changed());
    form.links[0].set("not a name!");
    assert!(form.changed() && !form.save(&mut a)); // refused in words, nothing sent
    assert!(form.message.starts_with("X: "), "{}", form.message);
    assert!(fx.sent("PATCH", "/rest/v1/profiles").is_empty());
    form.links[0].set("@maya_makes");
    form.banner = Some(2);
    assert!(form.save(&mut a), "{}", form.message);
    assert_eq!(fx.sent("PATCH", "/rest/v1/profiles").len(), 2); // the links, then the banner: no profile fields changed
    assert!(!form.changed());
    assert!(form.save(&mut a) && form.message == "Nothing changed.");
    assert_eq!(fx.sent("PATCH", "/rest/v1/profiles").len(), 2);
    let _ = fs::remove_dir_all(home);
}

/// The app at iPhone size (390 x 844 points, a notch and a home bar) into OKAY_SHOT_DIR (never the repository): Profile, Edit
/// profile, a public profile, Settings and its pages, and Achievements. Skipped without it.
#[test]
fn phone_pictures() {
    let Ok(dir) = std::env::var("OKAY_SHOT_DIR") else { return };
    let _t = turn();
    let home = sample_achievements("shots");
    let dir = PathBuf::from(dir);
    fs::create_dir_all(&dir).unwrap();
    let shots: &[(&str, &[&str])] = &[
        ("profile", &["--page", "profile"]),
        ("edit_profile", &["--page", "edit"]),
        ("downloads", &["--page", "downloads"]),
        ("list_something", &["--page", "listing-new"]),
        ("public_profile", &["--person", "sam"]),
        ("settings", &["--page", "settings"]),
        ("settings_privacy", &["--page", "privacy"]),
        ("settings_security", &["--page", "security"]),
        ("settings_alerts", &["--page", "alerts"]),
        ("settings_appearance", &["--page", "appearance"]),
        ("settings_storage", &["--page", "storage"]),
        ("about", &["--page", "about"]),
        ("achievements", &["--page", "achievements"]),
        ("menu", &["--page", "profile", "--menu"]),
    ];
    for (name, extra) in shots {
        let fx = Fixture::new(&format!("shot_{}", name));
        let a = fx.signed_in();
        let shot = dir.join(format!("{}.png", name));
        common::phone_shot(a, &fx.data, &fx.config, &shot, 16, extra);
    }
    let _ = fs::remove_dir_all(home);
}
