//! Profile: your profile (Profile's first page), Edit profile, and somebody's public profile, as the launcher's Account page and
//! public profile page have them, laid out for a phone: the banner in the profile colour, the picture, name, @handle, status and
//! about me, the numbers (level, achievements, games, hours played, friends), the showcase, recent activity and what you can do
//! (Edit profile; on someone else's: Add friend, Message, Follow, and Report or Block under More). Every value and action is the
//! account's ([`crate::Account`]: okay::Friends and okay::Profiles in C++), and your achievements and time played are the
//! launcher's files. Moved here from pages.rs (the profile page, Edit profile, signing out) and grown in place.

use super::chrome::{split, Sheet};
use super::forms::{Act, ReportTarget};
use super::kit::{Row, Variant};
use super::nav::Page;
use super::style::{self, radius, space, text};
use super::App;
use crate::{Account, Activity, Frame, Icon, Person, Profile, ProfileChanges, ReportKind, Rgba, TextBox};
use std::time::{SystemTime, UNIX_EPOCH};

pub(super) const GREY: Rgba = Rgba::rgb(120, 128, 146);

fn now() -> i64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs() as i64).unwrap_or(0)
}

/// "12 h", "45 min", "0 h": time played in short words.
pub fn hours(seconds: i64) -> String {
    if seconds >= 3600 {
        format!("{} h", seconds / 3600)
    } else if seconds >= 60 {
        format!("{} min", seconds / 60)
    } else {
        "0 h".into()
    }
}

/// One line of somebody's recent activity in plain words.
pub fn activity_line(a: &Activity) -> String {
    let d = a.detail.trim();
    match a.kind.as_str() {
        "achievement" if !d.is_empty() => format!("Unlocked {}", d),
        "achievement" => "Unlocked an achievement".into(),
        "playing" if !d.is_empty() => format!("Played {}", d.strip_prefix("Playing ").unwrap_or(d)),
        "playing" => "Played a game".into(),
        "publish" if !d.is_empty() => format!("Published {}", d),
        "publish" => "Published something".into(),
        "online" => "Came online".into(),
        _ if !d.is_empty() => d.to_string(),
        _ => "Was active".into(),
    }
}

/// Under the name: online now, what they are doing, or when they were last seen.
pub fn presence_line(online: bool, playing: &str, last_seen: i64, now: i64) -> String {
    if online {
        if playing.is_empty() {
            "Online".into()
        } else {
            playing.to_string()
        }
    } else if last_seen > 0 {
        format!("Last online {}", style::ago((now - last_seen).max(0)))
    } else {
        "Offline".into()
    }
}

/// A staff badge's words ("beta" -> "Beta tester").
pub fn badge_label(b: &str) -> String {
    match b {
        "staff" => "OkaySpace staff".into(),
        "developer" => "Developer".into(),
        "moderator" => "Moderator".into(),
        "beta" => "Beta tester".into(),
        "partner" => "Partner".into(),
        other => {
            let mut c = other.chars();
            c.next().map(|f| f.to_uppercase().collect::<String>() + c.as_str()).unwrap_or_default()
        }
    }
}

/// The profile colour for a saved index (the launcher's table; out of range is the default's).
pub fn profile_color(index: i32) -> Rgba {
    let all = crate::profile_colors();
    if all.is_empty() {
        return Rgba::rgb(60, 121, 204);
    }
    all[index.clamp(0, all.len() as i32 - 1) as usize].1
}

/// The profile editor: every field of the launcher's Account page, filled from the server once.
pub struct ProfileForm {
    pub name: TextBox,
    pub status: TextBox,
    pub bio: TextBox,
    pub game: TextBox,
    pub location: TextBox,
    pub avatar: TextBox,
    pub accent: i32,
    /// What the server had when the form was filled (None = not read yet, or it could not be read).
    pub loaded: Option<Profile>,
    /// The last load's or save's outcome in words.
    pub message: String,
}

impl Default for ProfileForm {
    fn default() -> Self {
        ProfileForm {
            name: TextBox::new(64),
            status: TextBox::new(128),
            bio: TextBox::new(512),
            game: TextBox::new(96),
            location: TextBox::new(96),
            avatar: TextBox::new(512),
            accent: 0,
            loaded: None,
            message: String::new(),
        }
    }
}

impl ProfileForm {
    /// Fill the boxes from the server.
    pub fn load(&mut self, account: &mut Account) -> bool {
        match account.profile() {
            Ok(p) => {
                self.fill(&p);
                self.loaded = Some(p);
                self.message.clear();
                true
            }
            Err(e) => {
                self.loaded = None;
                self.message = e.message;
                false
            }
        }
    }
    fn fill(&mut self, p: &Profile) {
        self.name.set(&p.display_name);
        self.status.set(&p.status);
        self.bio.set(&p.bio);
        self.game.set(&p.favorite_game);
        self.location.set(&p.location);
        self.avatar.set(&p.avatar_url);
        self.accent = p.accent;
    }
    /// Put the boxes back as the server has them.
    pub fn discard(&mut self) {
        if let Some(p) = self.loaded.clone() {
            self.fill(&p);
        }
    }
    /// Only what differs from what was loaded.
    pub fn changes(&self) -> ProfileChanges {
        let Some(old) = &self.loaded else { return ProfileChanges::default() };
        let pick = |new: String, was: &str| if new != was { Some(new) } else { None };
        ProfileChanges {
            display_name: pick(self.name.text(), &old.display_name),
            bio: pick(self.bio.text(), &old.bio),
            avatar_url: pick(self.avatar.text().trim().to_string(), &old.avatar_url),
            status: pick(self.status.text(), &old.status),
            favorite_game: pick(self.game.text(), &old.favorite_game),
            location: pick(self.location.text(), &old.location),
            accent: if self.accent != old.accent { Some(self.accent) } else { None },
        }
    }
    /// The boxes differ from what was loaded.
    pub fn changed(&self) -> bool {
        !self.changes().is_empty()
    }
    /// A picture must be an https address (or nothing): the app shows only pictures it can fetch safely.
    pub fn avatar_ok(&self) -> bool {
        let a = self.avatar.text();
        let a = a.trim();
        a.is_empty() || (a.starts_with("https://") && !a.contains(char::is_whitespace))
    }
    /// Save what changed; only the changed fields are sent.
    pub fn save(&mut self, account: &mut Account) -> bool {
        let Some(old) = self.loaded.clone() else {
            self.message = "The profile was not read yet.".into();
            return false;
        };
        if !self.avatar_ok() {
            self.message = "The picture must be an https:// address.".into();
            return false;
        }
        let c = self.changes();
        if c.is_empty() {
            self.message = "Nothing changed.".into();
            return true;
        }
        match account.set_profile(&c) {
            Ok(()) => {
                self.loaded = Some(Profile {
                    display_name: c.display_name.unwrap_or(old.display_name),
                    bio: c.bio.unwrap_or(old.bio),
                    avatar_url: c.avatar_url.unwrap_or(old.avatar_url),
                    friend_code: old.friend_code,
                    status: c.status.unwrap_or(old.status),
                    favorite_game: c.favorite_game.unwrap_or(old.favorite_game),
                    location: c.location.unwrap_or(old.location),
                    accent: c.accent.unwrap_or(old.accent),
                });
                self.message = "Profile saved.".into();
                true
            }
            Err(e) => {
                self.message = e.message;
                false
            }
        }
    }
}

/// Public profiles: yours (for the showcase, activity and counts on Profile) and the one open on the Person page.
#[derive(Default)]
pub struct People {
    /// Yours, read once a visit (None = not read yet).
    pub mine: Option<Person>,
    pub mine_read: bool,
    /// The Person page's: whom to open (an account id, or a username), and what was read.
    pub target: Option<(String, bool)>,
    pub shown: Option<Person>,
    pub fresh: bool,
    pub message: String,
}

/// What the profile card shows.
struct Hero {
    name: String,
    handle: String,
    presence: String,
    online: bool,
    verified: bool,
    quote: String,
    bio: String,
    color: Rgba,
    /// (big number, words under it); the first may carry a level bar.
    stats: Vec<(String, String)>,
    level_progress: Option<f32>,
}

impl App {
    /// Open somebody's public profile (by account id, or by username: a forum author). Others' pages can call this too.
    pub(super) fn open_person(&mut self, who: &str, by_username: bool) {
        self.people.target = Some((who.to_string(), by_username));
        self.people.fresh = false;
        self.people.shown = None;
        self.open(Page::Person);
    }

    /// Profile's first page, or the page on top of any section's stack (Edit, Friends, Notifications, Settings...).
    pub(super) fn profile_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.account.is_none() {
            let why = format!("The account could not be opened: {}", self.account_error);
            k.empty(f, "##noaccount", Icon::Info, "No account", &why, None, None);
            return;
        }
        if self.nav.page().needs_account() && !self.signed_in() {
            self.nav.signed_out();
        }
        match self.nav.page() {
            Page::Main => {
                if self.signed_in() {
                    self.profile_main(f)
                } else {
                    self.signed_out_page(f)
                }
            }
            Page::Edit => self.edit_page(f),
            Page::Friends => self.friends_page(f),
            Page::Notifications => self.notifications_page(f),
            Page::Person => self.person_page(f),
            Page::Achievements => self.achievements_page(f),
            p => self.settings_pages(f, p), // Settings and its pages (settings.rs)
        }
    }

    fn signed_out_page(&mut self, f: &mut Frame) {
        let k = self.k;
        self.test_version_card(f);
        let online = self.account.as_ref().is_some_and(|a| a.online());
        let line = if online {
            "Sign in to see your friends, invites and notifications."
        } else {
            "No account server is set up, so accounts are kept on this device only."
        };
        if k.empty(f, "##signedout", Icon::Person, "You're not signed in", line, Some(("Sign in", Icon::Person)), None) == Some(0) {
            self.open(Page::SignIn);
        }
        let rows = [
            Row::new("Achievements").icon(Icon::Sparkle, k.l.warning).sub("Unlocked in games on this device").chevron(),
            Row::new("Settings").icon(Icon::Gear, GREY).chevron(),
        ];
        match k.group(f, "##outsettings", &rows) {
            Some(0) => self.open(Page::Achievements),
            Some(1) => self.open(Page::Settings),
            _ => {}
        }
    }

    pub(super) fn sign_out(&mut self) {
        if let Some(a) = self.account.as_mut() {
            self.status = match a.sign_out() {
                Ok(()) => a.message(),
                Err(e) => e.message,
            };
        }
        self.signin.reset();
        self.social = Default::default();
        self.profile = Default::default();
        self.people = Default::default();
        self.settings = Default::default();
        self.nav.signed_out();
    }

    /// Your public profile (showcase, activity, friend count), read once a visit after the page has shown.
    fn read_mine(&mut self) {
        if self.people.mine_read {
            return;
        }
        self.read_ready(|a| &mut a.people, |p, a| {
            p.mine_read = true;
            let me = a.username();
            p.mine = a.open_person(&me, true).ok();
        });
        self.ach_watch.soon(); // your pins are known now
    }

    /// The card at the top of a profile: banner, picture, name, @handle, presence, status, about me and the numbers.
    fn profile_card(&mut self, f: &mut Frame, h: &Hero) {
        let k = self.k;
        let (x, y) = f.cursor();
        let w = k.col;
        let pad = 20.0;
        let banner = 92.0;
        let ar = 40.0;
        let quote_h = if h.quote.is_empty() { 0.0 } else { 24.0 };
        let bio_h = if h.bio.is_empty() { 0.0 } else { k.para_height(f, &h.bio, text::BODY, w - 2.0 * pad) + space::S };
        let stats_h = if h.stats.is_empty() { 0.0 } else { 64.0 };
        let total = banner + ar + 10.0 + 30.0 + 22.0 + quote_h + bio_h + space::M + stats_h + space::M;
        k.card(f, x, y, w, total, false);
        // the banner in the profile colour, with a soft shade and two planets
        f.fill_rect(x, y, w, banner, h.color, radius::LARGE);
        f.fill_rect(x, y + banner - radius::LARGE, w, radius::LARGE, h.color, 0.0);
        f.gradient(x, y + banner * 0.35, w, banner * 0.65, h.color.alpha(0.0), Rgba::rgba(0, 0, 0, 70));
        f.clipped(x, y, w, banner, |f| {
            f.fill_circle(x + w - 70.0, y + 18.0, 52.0, Rgba::rgba(255, 255, 255, 30));
            f.fill_circle(x + w - 150.0, y + 70.0, 18.0, Rgba::rgba(255, 255, 255, 24));
        });
        // the picture over the banner's edge, and the presence dot
        let (cx, cy) = (x + pad + ar, y + banner);
        f.fill_circle(cx, cy, ar + 4.0, k.l.card);
        k.avatar(f, cx, cy, ar, if h.name.is_empty() { "?" } else { &h.name });
        f.fill_circle(cx + ar * 0.72, cy + ar * 0.72, 9.0, k.l.card);
        f.fill_circle(cx + ar * 0.72, cy + ar * 0.72, 6.5, if h.online { k.l.success } else { k.l.faint });
        let mut ty = y + banner + ar + 10.0;
        let name = style::fit(&h.name, w - 2.0 * pad - 30.0, |s| f.measure(s, text::TITLE).0);
        k.strong(f, x + pad, ty, &name, k.l.text, text::TITLE);
        if h.verified {
            let nw = k.width(f, &name, text::TITLE);
            f.fill_circle(x + pad + nw + 14.0, ty + 13.0, 9.0, k.l.accent);
            f.icon(Icon::Check, x + pad + nw + 14.0, ty + 13.0, 12.0, k.l.on_accent);
        }
        ty += 30.0;
        let sub = format!("{}  \u{b7}  {}", h.handle, h.presence);
        let sub = style::fit(&sub, w - 2.0 * pad, |s| f.measure(s, text::BODY).0);
        f.draw_text(x + pad, ty, &sub, k.l.dim, text::BODY);
        ty += 22.0;
        if !h.quote.is_empty() {
            let q = style::fit(&format!("\u{201c}{}\u{201d}", h.quote), w - 2.0 * pad, |s| f.measure(s, text::BODY).0);
            f.draw_text(x + pad, ty + 2.0, &q, k.l.text, text::BODY);
            ty += quote_h;
        }
        if !h.bio.is_empty() {
            ty += 4.0;
            ty += k.para_at(f, x + pad, ty, &h.bio, text::BODY, k.l.dim, w - 2.0 * pad, false) + space::S - 4.0;
        }
        ty += space::M;
        if !h.stats.is_empty() {
            f.line(x + pad, ty, x + w - pad, ty, k.l.line, 1.0);
            let n = h.stats.len() as f32;
            let cw = (w - 2.0 * pad) / n;
            for (i, (big, small)) in h.stats.iter().enumerate() {
                let sx = x + pad + cw * i as f32;
                let bw = k.width(f, big, text::HEADLINE);
                k.strong(f, sx + (cw - bw) * 0.5, ty + 10.0, big, k.l.text, text::HEADLINE);
                let s = style::fit(small, cw - 4.0, |t| f.measure(t, text::CAPTION).0);
                let sw = k.width(f, &s, text::CAPTION);
                f.draw_text(sx + (cw - sw) * 0.5, ty + 34.0, &s, k.l.dim, text::CAPTION);
                if i == 0 {
                    if let Some(p) = h.level_progress {
                        let bx = sx + cw * 0.2;
                        f.fill_rect(bx, ty + 54.0, cw * 0.6, 4.0, k.l.fill, 2.0);
                        f.fill_rect(bx, ty + 54.0, cw * 0.6 * p.clamp(0.0, 1.0), 4.0, h.color, 2.0);
                    }
                }
            }
        }
        f.reserve(w, total + space::L);
    }

    fn profile_main(&mut self, f: &mut Frame) {
        let k = self.k;
        let ready = self.social_ready();
        if self.profile.loaded.is_none() && self.profile.message.is_empty() {
            self.read_ready(|a| &mut a.profile, |p, a| {
                p.load(a);
            });
        }
        if ready {
            self.read_mine();
        }
        let username = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        let p = self.profile.loaded.clone().unwrap_or_default();
        let name = if p.display_name.is_empty() { username.clone() } else { p.display_name.clone() };
        let mine = self.ach_watch.mine.clone();
        let games = self.launcher.games();
        let played: i64 = games.iter().map(|g| g.seconds).sum();
        let friends = self.social.friends.iter().filter(|x| !x.pending).count();
        let status = self.settings.prefs.online_status;
        let online = self.account.as_ref().is_some_and(|a| a.online());
        let hero = Hero {
            name: name.clone(),
            handle: format!("@{}", username),
            presence: if online { crate::online_status_label(status) } else { "Account on this device".into() },
            online: online && status != 2,
            verified: self.people.mine.as_ref().is_some_and(|m| m.verified),
            quote: p.status.clone(),
            bio: p.bio.clone(),
            color: profile_color(p.accent),
            stats: vec![
                (format!("Level {}", mine.level), format!("{} points", mine.points)),
                (mine.list.len().to_string(), "achievements".into()),
                (hours(played), "played".into()),
                (if ready { friends.to_string() } else { "\u{2013}".into() }, if friends == 1 { "friend" } else { "friends" }.into()),
            ],
            level_progress: Some(mine.progress),
        };
        self.profile_card(f, &hero);
        match k.button_pair(
            f,
            "##profacts",
            ("Edit profile", Some(Icon::Pencil), Variant::Secondary),
            ("View as others", Some(Icon::Eye), Variant::Tonal),
        ) {
            Some(0) => self.open(Page::Edit),
            Some(_) => self.open_person(&username, true),
            None => {}
        }
        if !self.profile.message.is_empty() && self.profile.loaded.is_none() {
            let m = self.profile.message.clone();
            k.note(f, Icon::Info, k.l.warning, &m);
        }
        // the showcase: pinned achievements, favourite game, where, friend code
        let pins: Vec<_> = mine.list.iter().filter(|a| a.pinned).cloned().collect();
        let mut show: Vec<Row> =
            pins.iter().map(|a| Row::new(a.label.clone()).icon(Icon::Sparkle, k.l.warning).value(format!("{} pts", a.points))).collect();
        if !p.favorite_game.is_empty() {
            show.push(Row::new(p.favorite_game.clone()).icon(Icon::Gamepad, k.l.success).sub("Favourite game"));
        }
        if !p.location.is_empty() {
            show.push(Row::new(p.location.clone()).icon(Icon::Home, k.l.info).sub("Location"));
        }
        if !p.friend_code.is_empty() {
            show.push(Row::new(p.friend_code.clone()).icon(Icon::Friends, k.l.accent).sub("Friend code: friends add you with it"));
        }
        if !show.is_empty() {
            k.section(f, "Showcase", None);
            k.group(f, "##showcase", &show);
        }
        if let Some(me) = self.people.mine.clone() {
            if !me.activity.is_empty() {
                k.section(f, "Recent activity", None);
                let t = now();
                let rows: Vec<Row> = me
                    .activity
                    .iter()
                    .take(5)
                    .map(|a| Row::new(activity_line(a)).icon(Icon::Sparkle, k.l.info).sub(style::ago((t - a.when).max(0))))
                    .collect();
                k.group(f, "##activity", &rows);
            }
        }
        let (requests, unread) = if ready { (self.social.incoming().len(), self.social.unread()) } else { (0, 0) };
        let ach = Row::new("Achievements").icon(Icon::Sparkle, k.l.warning).value(mine.list.len().to_string()).chevron();
        let mut fr = Row::new("Friends and invites").icon(Icon::Friends, k.l.accent).chevron();
        fr = if requests > 0 { fr.badge(format!("{} new", requests), k.l.danger) } else { fr.value(format!("{}", friends)) };
        let mut nr = Row::new("Notifications").icon(Icon::Bell, k.l.danger).chevron();
        if unread > 0 {
            nr = nr.badge(format!("{} new", unread), k.l.danger);
        }
        let mut mr = Row::new("Messages").icon(Icon::Chat, k.l.info).chevron();
        if self.chats.unread > 0 {
            mr = mr.badge(format!("{} new", self.chats.unread), k.l.danger);
        }
        k.section(f, "Your things", None);
        let rows = [ach, fr, mr, nr, Row::new("Settings").icon(Icon::Gear, GREY).chevron()];
        match k.group(f, "##profilelinks", &rows) {
            Some(0) => self.open(Page::Achievements),
            Some(1) => self.open(Page::Friends),
            Some(2) => self.open(Page::Messages),
            Some(3) => self.open(Page::Notifications),
            Some(4) => self.open(Page::Settings),
            _ => {}
        }
        if k.group(f, "##signout", &[Row::new("Sign out").icon(Icon::SignOut, k.l.danger).tint(k.l.danger)]).is_some() {
            self.sign_out();
        }
    }

    fn edit_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.profile.loaded.is_none() && !self.read_ready(|a| &mut a.profile, |p, a| {
            p.load(a);
        }) {
            k.skeleton_rows(f, 4); // read on the reading thread (work.rs)
            return;
        }
        if self.profile.loaded.is_none() {
            let m = format!("The profile could not be read: {}", self.profile.message);
            if k.empty(f, "##noprofile", Icon::Info, "Not available", &m, Some(("Try again", Icon::Refresh)), None) == Some(0) {
                self.profile.message.clear();
                self.profile.loaded = None;
            }
            return;
        }
        // a small preview of the card: the colour and the name as they will look
        let name = self.profile.name.text();
        let shown = if name.is_empty() { self.account.as_ref().map(|a| a.username()).unwrap_or_default() } else { name };
        let color = profile_color(self.profile.accent);
        let (x, y) = f.cursor();
        k.card(f, x, y, k.col, 96.0, false);
        f.fill_rect(x, y, k.col, 44.0, color, radius::LARGE);
        f.fill_rect(x, y + 26.0, k.col, 18.0, color, 0.0);
        f.fill_circle(x + 52.0, y + 48.0, 30.0, k.l.card);
        k.avatar(f, x + 52.0, y + 48.0, 26.0, if shown.is_empty() { "?" } else { &shown });
        let st = self.profile.status.text();
        let nm = style::fit(&shown, k.col - 110.0, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, x + 92.0, y + 50.0, &nm, k.l.text, text::HEADLINE);
        if !st.is_empty() {
            let s = style::fit(&st, k.col - 110.0, |t| f.measure(t, text::CAPTION).0);
            f.draw_text(x + 92.0, y + 72.0, &s, k.l.dim, text::CAPTION);
        }
        f.reserve(k.col, 96.0 + space::L);
        let fields: [(&str, &str, &str); 5] = [
            ("Display name", "##name", "What friends see (empty: your username)"),
            ("Status", "##status", "A one-line status under your name"),
            ("About me", "##bio", "A few words about you"),
            ("Favourite game", "##game", "A game you want to show off"),
            ("Location", "##location", "Optional"),
        ];
        for (i, (label, id, hint)) in fields.iter().enumerate() {
            k.label(f, label);
            f.next_width(k.col);
            let b = match i {
                0 => &mut self.profile.name,
                1 => &mut self.profile.status,
                2 => &mut self.profile.bio,
                3 => &mut self.profile.game,
                _ => &mut self.profile.location,
            };
            f.input(id, hint, b, false);
            f.reserve(k.col, space::M);
        }
        k.label(f, "Picture (a link to a square PNG or JPEG, https only)");
        f.next_width(k.col);
        f.input("##avatar", "https://...", &mut self.profile.avatar, false);
        if !self.profile.avatar_ok() {
            f.reserve(k.col, space::XS);
            k.label(f, "The picture must be an https:// address.");
        }
        f.reserve(k.col, space::M);
        k.label(f, "Profile colour (your banner and accents)");
        let colors = crate::profile_colors();
        let (x, y) = f.cursor();
        let n = colors.len().max(1) as f32;
        let d = ((k.col - (n - 1.0) * space::S) / n).min(44.0);
        for (i, (cname, c)) in colors.iter().enumerate() {
            let cx = x + d * 0.5 + i as f32 * (d + space::S);
            let hit = k.hit(f, &format!("##col{}", cname), cx - d * 0.5, y, d, d);
            if hit.pressed {
                self.profile.accent = i as i32;
            }
            if self.profile.accent == i as i32 {
                f.stroke_circle(cx, y + d * 0.5, d * 0.5, k.l.text, 2.0);
            }
            f.fill_circle(cx, y + d * 0.5, d * 0.5 - 4.0, *c);
        }
        f.reserve(k.col, d + space::S);
        let cn = colors.get(self.profile.accent.max(0) as usize).map(|c| c.0.clone()).unwrap_or_default();
        k.label(f, &cn);
        f.reserve(k.col, space::M);
        let changed = self.profile.changed();
        match k.button_pair(
            f,
            "##saveprofile",
            (if changed { "Save" } else { "Nothing changed" }, Some(Icon::Check), Variant::Primary),
            ("Discard", None, Variant::Secondary),
        ) {
            Some(0) if changed => {
                if let Some(a) = self.account.as_mut() {
                    self.profile.save(a);
                }
                self.people.mine_read = false;
                self.haptic(1);
            }
            Some(1) => self.profile.discard(),
            _ => {}
        }
        if !self.profile.message.is_empty() {
            let m = self.profile.message.clone();
            let ok = super::chrome::ToastKind::of(&m) == super::chrome::ToastKind::Done;
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.warning }, &m);
        }
    }

    /// Somebody's public profile, as others see it (your own too, from View as others).
    fn person_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.people.fresh {
            if !self.read_now() {
                k.skeleton(f, f.cursor().0, f.cursor().1, k.col, 220.0, radius::LARGE);
                f.reserve(k.col, 220.0 + space::L);
                k.skeleton_rows(f, 3);
                return;
            }
            self.people.fresh = true;
            if self.people.target.is_none() {
                // no one named: your own profile, as others see it
                let me = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
                self.people.target = Some((me, true));
            }
            if let (Some(a), Some((who, by_name))) = (self.account.as_mut(), self.people.target.clone()) {
                match a.open_person(&who, by_name) {
                    Ok(p) => {
                        self.people.shown = Some(p);
                        self.people.message.clear();
                    }
                    Err(e) => {
                        self.people.shown = None;
                        self.people.message = e.message;
                    }
                }
            }
        }
        let Some(p) = self.people.shown.clone() else {
            let m = if self.people.message.is_empty() { "Nobody to show.".to_string() } else { self.people.message.clone() };
            if k.empty(f, "##noperson", Icon::Person, "Profile not available", &m, Some(("Try again", Icon::Refresh)), None) == Some(0) {
                self.people.fresh = false;
            }
            return;
        };
        let t = now();
        let mut stats = vec![(p.achievements.len().to_string(), "achievements".to_string())];
        if p.seconds_played > 0 {
            stats.push((hours(p.seconds_played), "played".into()));
        }
        if let Some(n) = p.friends {
            stats.push((n.to_string(), if n == 1 { "friend" } else { "friends" }.into()));
        }
        if let Some(n) = p.followers {
            stats.push((n.to_string(), if n == 1 { "follower" } else { "followers" }.into()));
        }
        let hero = Hero {
            name: p.display_name.clone(),
            handle: format!("@{}", p.username),
            presence: presence_line(p.online, &p.playing, p.last_seen, t),
            online: p.online,
            verified: p.verified,
            quote: p.status.clone(),
            bio: p.bio.clone(),
            color: profile_color(p.banner_accent.unwrap_or(p.accent)),
            stats,
            level_progress: None,
        };
        self.profile_card(f, &hero);
        let mut tapped: Option<&str> = None;
        if p.is_me {
            k.note(f, Icon::Eye, k.l.info, "This is how other people see your profile.");
        } else {
            // the main action, then Message / Follow / More
            let (label, icon, v, what) = match p.friend_status.as_str() {
                "accepted" => ("Friends", Icon::Check, Variant::Secondary, "unfriend"),
                "pending" if p.incoming => ("Accept friend request", Icon::Check, Variant::Primary, "accept"),
                "pending" => ("Request sent (take back)", Icon::Close, Variant::Secondary, "unfriend"),
                _ => ("Add friend", Icon::Plus, Variant::Primary, "add"),
            };
            if k.button(f, "##personmain", label, Some(icon), v) {
                tapped = Some(what);
            }
            let (x, y) = f.cursor();
            let bw = split(k.col, 3);
            let friends = p.friend_status == "accepted";
            if k.button_at(f, "##pmsg", x, y, bw, 44.0, "Message", Some(Icon::Chat), Variant::Tonal, friends) {
                tapped = Some("message");
            }
            let fl = if p.i_follow { "Following" } else { "Follow" };
            if k.button_at(f, "##pfollow", x + bw + space::S, y, bw, 44.0, fl, None, Variant::Tonal, p.followers.is_some()) {
                tapped = Some("follow");
            }
            if k.button_at(f, "##pmore", x + 2.0 * (bw + space::S), y, bw, 44.0, "More", Some(Icon::More), Variant::Tonal, true) {
                tapped = Some("more");
            }
            f.reserve(k.col, 44.0 + space::M);
            if !friends {
                k.label(f, "Messages are for friends. Add them first.");
            }
        }
        if !p.badges.is_empty() {
            let (mut x, y) = f.cursor();
            for b in &p.badges {
                x += k.badge(f, x, y, &badge_label(b), k.l.accent) + space::S;
            }
            f.reserve(k.col, 22.0 + space::M);
        }
        let mut about = Vec::new();
        if !p.favorite_game.is_empty() {
            about.push(Row::new(p.favorite_game.clone()).icon(Icon::Gamepad, k.l.success).sub("Favourite game"));
        }
        if !p.location.is_empty() {
            about.push(Row::new(p.location.clone()).icon(Icon::Home, k.l.info).sub("Location"));
        }
        if p.member_since > 0 {
            about.push(Row::new(format!("Joined {}", style::ago((t - p.member_since).max(0)))).icon(Icon::Person, GREY));
        }
        if !about.is_empty() {
            k.group(f, "##pabout", &about);
        }
        let pinned: Vec<_> = p.achievements.iter().filter(|a| a.pinned).collect();
        if !pinned.is_empty() {
            k.section(f, "Showcase", None);
            let rows: Vec<Row> = pinned
                .iter()
                .map(|a| Row::new(a.label.clone()).icon(Icon::Sparkle, k.l.warning).value(format!("{} pts", a.points)))
                .collect();
            k.group(f, "##pshow", &rows);
        }
        if p.achievements_shown {
            k.section(f, &format!("Achievements \u{b7} {} points", p.achievement_points), None);
            if p.achievements.is_empty() {
                k.note(f, Icon::Sparkle, k.l.warning, "No achievements shown yet.");
            } else {
                let rows: Vec<Row> = p
                    .achievements
                    .iter()
                    .take(5)
                    .map(|a| {
                        Row::new(a.label.clone())
                            .icon(Icon::Sparkle, k.l.warning)
                            .sub(style::ago((t - a.when).max(0)))
                            .value(format!("{} pts", a.points))
                    })
                    .collect();
                k.group(f, "##pach", &rows);
            }
        }
        if !p.playtime.is_empty() {
            k.section(f, "Most played", None);
            let rows: Vec<Row> = p
                .playtime
                .iter()
                .take(5)
                .map(|g| Row::new(g.title.clone()).icon(Icon::Gamepad, k.l.success).value(hours(g.seconds)))
                .collect();
            k.group(f, "##pplay", &rows);
        }
        self.creations_of(f, &p.id, &p.username); // their listings on the Marketplace (marketplace.rs)
        if !p.activity.is_empty() {
            k.section(f, "Recent activity", None);
            let rows: Vec<Row> = p
                .activity
                .iter()
                .take(6)
                .map(|a| Row::new(activity_line(a)).icon(Icon::Sparkle, k.l.info).sub(style::ago((t - a.when).max(0))))
                .collect();
            k.group(f, "##pact", &rows);
        }
        let Some(what) = tapped else { return };
        let Some(a) = self.account.as_mut() else { return };
        let done = match what {
            "add" => Some(a.person_add_friend()),
            "accept" => Some(a.person_accept()),
            "unfriend" => Some(a.person_unfriend()),
            "follow" => Some(a.person_follow(!p.i_follow)),
            _ => None,
        };
        if let Some(r) = done {
            self.status = match r {
                Ok(()) => a.message(),
                Err(e) => e.message,
            };
            self.people.shown = a.person().ok();
            self.social.fresh = false;
            self.haptic(1);
            return;
        }
        if what == "message" {
            let fr = crate::Friend {
                name: p.display_name.clone(),
                username: p.username.clone(),
                line: String::new(),
                row: 0,
                pending: false,
                incoming: false,
                online: p.online,
            };
            // the friendship row is the friends list's (okay_account_chat_start takes it)
            let row = self.social.friends.iter().find(|x| x.username == p.username).map(|x| x.row);
            match row {
                Some(r) => self.message_friend(&crate::Friend { row: r, ..fr }),
                None => self.status = "Open Friends once, then try again.".into(),
            }
            return;
        }
        // More: report or block them (the Options sheet, community.rs)
        let target = ReportTarget { kind: ReportKind::Player, id: p.id.clone(), what: p.display_name.clone() };
        self.actions = vec![Act::Report(target), Act::Block { id: p.id.clone(), name: p.username.clone(), shown: p.display_name.clone() }];
        self.actions_about = p.display_name.clone();
        self.open_sheet(Sheet::Actions);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn words() {
        assert_eq!(hours(7300), "2 h");
        assert_eq!(hours(600), "10 min");
        assert_eq!(hours(5), "0 h");
        let a = |k: &str, d: &str| Activity { kind: k.into(), detail: d.into(), when: 0 };
        assert_eq!(activity_line(&a("achievement", "First Victory")), "Unlocked First Victory");
        assert_eq!(activity_line(&a("playing", "Playing Star Arena")), "Played Star Arena");
        assert_eq!(activity_line(&a("publish", "Moss Kart")), "Published Moss Kart");
        assert_eq!(activity_line(&a("online", "")), "Came online");
        assert_eq!(activity_line(&a("achievement", "")), "Unlocked an achievement");
        assert_eq!(activity_line(&a("wave", "")), "Was active");
        assert_eq!(presence_line(true, "", 0, 100), "Online");
        assert_eq!(presence_line(true, "Playing Kart", 0, 100), "Playing Kart");
        assert_eq!(presence_line(false, "", 0, 100), "Offline");
        assert!(presence_line(false, "", 100, 100 + 7200).starts_with("Last online "));
        assert_eq!(badge_label("beta"), "Beta tester");
        assert_eq!(badge_label("helper"), "Helper");
    }

    #[test]
    fn the_form_sends_only_what_changed() {
        let mut form = ProfileForm::default();
        assert!(!form.changed() && form.changes().is_empty()); // nothing read yet
        let p =
            Profile { display_name: "Maya".into(), status: "Busy".into(), favorite_game: "Moss".into(), accent: 3, ..Default::default() };
        form.fill(&p);
        form.loaded = Some(p);
        assert!(!form.changed());
        form.location.set("Oslo");
        form.accent = 5;
        let c = form.changes();
        assert_eq!((c.location.as_deref(), c.accent, c.display_name.as_deref()), (Some("Oslo"), Some(5), None));
        form.discard();
        assert!(!form.changed() && form.accent == 3);
        form.avatar.set("http://example.com/a.png");
        assert!(!form.avatar_ok());
        form.avatar.set(" https://example.com/a.png ");
        assert!(form.avatar_ok());
    }
}
