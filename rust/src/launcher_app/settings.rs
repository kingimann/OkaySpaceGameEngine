//! Settings: the launcher's Settings and Account pages, laid out for a phone. The first page lists the groups (Account and
//! security, Privacy and safety, Notifications, Appearance, Storage, This device on a PC, About); each opens its own page.
//! Every setting is the launcher's own: the switches are launcher.cfg's lines under the launcher's names (one file, so the
//! launcher on the same computer follows them), who can reach you is the account's privacy settings, blocked people the
//! account's block list, the look is OkayUI's design (appearance.json, shared with the launcher and the editor), and the
//! password, email, username, Download my data and Delete account are the account service's. Settings that only mean something
//! on a PC are left out on a phone (nav::settings_rows says which). Moved here from pages.rs (Settings, This device, About,
//! the Delete account sheet) and grown in place.

use super::chrome::Sheet;
use super::kit::{Row, Variant};
use super::nav::{settings_rows, Device, Page};
use super::profile::GREY;
use super::style::{radius, space, text};
use super::{break_path, App};
use crate::{Blocked, Frame, Icon, Permission, Privacy, Reach, TextBox};
use std::path::Path;

/// One switch kept in launcher.cfg: its key (the launcher's), words, what it does, and its value when the file has no line.
pub struct Switch {
    pub key: &'static str,
    pub label: &'static str,
    pub sub: &'static str,
    pub default: bool,
}

const fn sw(key: &'static str, label: &'static str, sub: &'static str, default: bool) -> Switch {
    Switch { key, label, sub, default }
}

/// Privacy and safety's switches (the launcher's Settings > Privacy & Safety, "What others see").
pub const PRIVACY_SWITCHES: [Switch; 5] = [
    sw("share_presence", "Share what I'm playing", "Friends see the game you're in.", true),
    sw("share_playtime", "Show my playtime", "Hours per game on your public profile.", true),
    sw("read_receipts", "Read receipts", "Off: no one sees you read, nor you them.", true),
    sw("typing_indicator", "Typing indicator", "People see when you're typing to them.", true),
    sw("link_previews", "Show link previews", "A card under links (it contacts the site).", true),
];

/// Notifications' switches (the launcher's Settings > Chat & Notifications).
pub const ALERT_SWITCHES: [Switch; 8] = [
    sw("notify_on", "Notifications", "When the app is in the background.", true),
    sw("notify_messages", "Messages", "A new direct message to you.", true),
    sw("notify_friend_requests", "Friend requests", "Someone wants to be your friend.", true),
    sw("notify_invites", "Invites", "A friend invites you to a game or a party.", true),
    sw("notify_updates", "Updates", "A new version, or an update done.", true),
    sw("notify_downloads", "Downloads", "A download finished or failed.", true),
    sw("notify_dnd", "Do not disturb", "None at all; they still collect here.", false),
    sw("chat_sounds", "Message sound", "A chime for a message while open.", true),
];

/// The launcher.cfg key of your own status (0 Online, 1 Away, 2 Invisible, 3 Do not disturb).
pub const STATUS_KEY: &str = "online_status";
pub const STATUS_WORDS: [&str; 4] = ["Online", "Away", "Invisible", "Do not disturb"];

/// The text sizes offered (OkayUI's design: 0.85 to 1.3 times).
pub const TEXT_SIZES: [(&str, f32); 4] = [("Smaller", 0.9), ("Default", 1.0), ("Larger", 1.15), ("Largest", 1.3)];
pub const SCHEMES: [&str; 3] = ["Like this device", "Dark", "Light"];

/// The launcher.cfg settings the app shows, read once (a missing line is the launcher's default).
#[derive(Debug, Clone, PartialEq)]
pub struct Prefs {
    pub online_status: i32,
    on: Vec<(&'static str, bool)>,
}

impl Default for Prefs {
    fn default() -> Self {
        Prefs::load(|_| None)
    }
}

impl Prefs {
    /// Read from launcher.cfg through `get` (a key's value, None when the file has no line).
    pub fn load(get: impl Fn(&str) -> Option<String>) -> Prefs {
        let on = PRIVACY_SWITCHES
            .iter()
            .chain(ALERT_SWITCHES.iter())
            .map(|s| (s.key, get(s.key).map(|v| v.trim() != "0" && !v.trim().is_empty()).unwrap_or(s.default)))
            .collect();
        let online_status = get(STATUS_KEY).and_then(|v| v.trim().parse::<i32>().ok()).filter(|v| (0..4).contains(v)).unwrap_or(0);
        Prefs { online_status, on }
    }
    pub fn get(&self, key: &str) -> bool {
        self.on.iter().find(|(k, _)| *k == key).map(|(_, v)| *v).unwrap_or(false)
    }
    /// Flip a switch; the line to write ("1" or "0", as the launcher writes it).
    pub fn flip(&mut self, key: &str) -> Option<(&'static str, &'static str)> {
        let e = self.on.iter_mut().find(|(k, _)| *k == key)?;
        e.1 = !e.1;
        Some((e.0, if e.1 { "1" } else { "0" }))
    }
}

/// The text size choice nearest to `v`.
pub fn text_size_index(v: f32) -> usize {
    TEXT_SIZES
        .iter()
        .enumerate()
        .min_by(|a, b| (a.1 .1 - v).abs().partial_cmp(&(b.1 .1 - v).abs()).unwrap_or(std::cmp::Ordering::Equal))
        .map(|(i, _)| i)
        .unwrap_or(1)
}

/// "1.4 MB" and the like.
pub fn size_words(bytes: u64) -> String {
    const KB: f64 = 1024.0;
    let b = bytes as f64;
    if b >= KB * KB * KB {
        format!("{:.1} GB", b / (KB * KB * KB))
    } else if b >= KB * KB {
        format!("{:.1} MB", b / (KB * KB))
    } else if b >= KB {
        format!("{:.0} KB", b / KB)
    } else {
        format!("{} bytes", bytes)
    }
}

/// The size of a folder and how many files it holds (stops counting after `cap` entries: (bytes, files, complete)).
pub fn folder_size(dir: &Path, cap: usize) -> (u64, usize, bool) {
    let mut stack = vec![dir.to_path_buf()];
    let (mut bytes, mut files, mut seen) = (0u64, 0usize, 0usize);
    while let Some(d) = stack.pop() {
        let Ok(rd) = std::fs::read_dir(&d) else { continue };
        for e in rd.flatten() {
            seen += 1;
            if seen > cap {
                return (bytes, files, false);
            }
            let Ok(m) = e.metadata() else { continue };
            if m.is_dir() {
                stack.push(e.path());
            } else {
                bytes += m.len();
                files += 1;
            }
        }
    }
    (bytes, files, true)
}

/// Words for the phone's notification permission.
pub fn permission_words(p: Permission) -> &'static str {
    match p {
        Permission::Allowed => "Allowed",
        Permission::NotAsked => "Not asked yet",
        Permission::Refused => "Not allowed",
        Permission::RefusedForGood => "Not allowed (change it in the phone's settings)",
        Permission::Restricted => "Not allowed on this phone",
    }
}

/// What the Settings pages keep between frames.
pub struct SettingsState {
    pub prefs: Prefs,
    pub prefs_read: bool,
    /// Who can reach you, as the account has it (None = not read yet).
    pub privacy: Option<Privacy>,
    pub blocked: Option<Vec<Blocked>>,
    pub note: String,
    pub username: TextBox,
    pub email: TextBox,
    pub password: TextBox,
    pub password2: TextBox,
    /// Storage: (bytes, files, complete) of the data folder, read once a visit.
    pub storage: Option<(u64, usize, bool)>,
}

impl Default for SettingsState {
    fn default() -> Self {
        SettingsState {
            prefs: Prefs::default(),
            prefs_read: false,
            privacy: None,
            blocked: None,
            note: String::new(),
            username: TextBox::new(32),
            email: TextBox::new(128),
            password: TextBox::new(128),
            password2: TextBox::new(128),
            storage: None,
        }
    }
}

impl App {
    fn prefs(&mut self) -> &mut Prefs {
        if !self.settings.prefs_read {
            self.settings.prefs = Prefs::load(|k| self.launcher.setting(k));
            self.settings.prefs_read = true;
        }
        &mut self.settings.prefs
    }

    /// Settings and its pages.
    pub(super) fn settings_pages(&mut self, f: &mut Frame, p: Page) {
        match p {
            Page::Device => self.device_page(f),
            Page::About => self.about_page(f),
            Page::Security => self.security_page(f),
            Page::Privacy => self.privacy_page(f),
            Page::Alerts => self.alerts_page(f),
            Page::Appearance => self.appearance_page(f),
            Page::Storage => self.storage_page(f),
            Page::Notices => self.notices_page(f),
            Page::Settings | Page::Delete => self.settings_page(f),
            _ => {} // Messages, the servers and the forums: community.rs (App::community_page)
        }
    }

    /// A list of switches in one card: which row was tapped (its switch is flipped by the caller).
    fn switch_group(&mut self, f: &mut Frame, id: &str, rows: &[(&str, &str, bool, bool)]) -> Option<usize> {
        let k = self.k;
        let (x, y) = f.cursor();
        // the value keeps the row's words clear of the switch
        let list: Vec<Row> = rows.iter().map(|(t, s, _, _)| Row::new(*t).sub(*s).value("\u{2003}\u{2003}\u{2003}")).collect();
        let tapped = k.group(f, id, &list);
        let mut ry = y;
        for (i, (_, _, on, enabled)) in rows.iter().enumerate() {
            let h = super::kit::Kit::row_height(&list[i]);
            let (tw, th) = (50.0, 30.0);
            let tx = x + k.col - space::L - tw;
            let ty = ry + (h - th) * 0.5;
            let track = if !enabled {
                k.l.fill
            } else if *on {
                k.l.success
            } else {
                k.l.fill_pressed
            };
            f.fill_rect(tx, ty, tw, th, track, radius::PILL);
            let kx = if *on { tx + tw - th * 0.5 } else { tx + th * 0.5 };
            f.fill_circle(kx, ty + th * 0.5, th * 0.5 - 3.0, if *enabled { crate::Rgba::rgb(255, 255, 255) } else { k.l.faint });
            ry += h;
        }
        tapped.filter(|i| rows[*i].3)
    }

    /// A choice of a few answers in one card: the title, what it means, and the answers side by side. The answer tapped.
    #[allow(clippy::too_many_arguments)]
    fn choice(&mut self, f: &mut Frame, id: &str, title: &str, sub: &str, options: &[&str], value: usize, enabled: bool) -> Option<usize> {
        let k = self.k;
        let (x, y) = f.cursor();
        let w = k.col;
        let pad = space::L;
        let sub_h = if sub.is_empty() { 0.0 } else { k.para_height(f, sub, text::BODY - 1.5, w - 2.0 * pad) + 4.0 };
        let total = pad + 24.0 + sub_h + space::S + 40.0 + pad;
        k.card(f, x, y, w, total, false);
        k.strong(f, x + pad, y + pad, title, k.l.text, text::HEADLINE - 1.0);
        if !sub.is_empty() {
            k.para_at(f, x + pad, y + pad + 24.0, sub, text::BODY - 1.5, k.l.dim, w - 2.0 * pad, false);
        }
        let by = y + pad + 24.0 + sub_h + space::S;
        let n = options.len().max(1) as f32;
        let bw = (w - 2.0 * pad - 4.0) / n;
        f.fill_rect(x + pad, by, w - 2.0 * pad, 40.0, k.l.fill, radius::MEDIUM);
        let mut r = None;
        for (i, o) in options.iter().enumerate() {
            let bx = x + pad + 2.0 + bw * i as f32;
            let on = i == value;
            if on {
                f.fill_rect(bx, by + 2.0, bw, 36.0, if enabled { k.l.accent } else { k.l.fill_pressed }, radius::MEDIUM - 2.0);
            }
            let size = if n > 3.0 { text::CAPTION } else { text::BODY - 1.0 };
            let label = super::style::fit(o, bw - 6.0, |s| f.measure(s, size).0);
            let (tw, th) = f.measure(&label, size);
            let c = if !enabled {
                k.l.faint
            } else if on {
                k.l.on_accent
            } else {
                k.l.text
            };
            f.draw_text(bx + (bw - tw) * 0.5, by + 20.0 - th * 0.5, &label, c, size);
            if enabled && k.hit(f, &format!("{}#{}", id, i), bx, by, bw, 40.0).pressed && !on {
                r = Some(i);
            }
        }
        f.reserve(w, total + space::M);
        r
    }

    fn say(&mut self, r: crate::Result<()>) -> bool {
        let ok = r.is_ok();
        self.status = match r {
            Ok(()) => self.account.as_ref().map(|a| a.message()).unwrap_or_default(),
            Err(e) => e.message,
        };
        ok
    }

    // ---- the first page --------------------------------------------------------------------------------------------------

    fn settings_page(&mut self, f: &mut Frame) {
        let k = self.k;
        k.section(f, "Account", None);
        if self.signed_in() {
            let who = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
            let online = self.account.as_ref().is_some_and(|a| a.online());
            let rows = [
                Row::new(format!("Signed in as {}", who)).avatar(self.display_name(), None).sub(if online {
                    "An online OkaySpace account"
                } else {
                    "An account kept on this device"
                }),
                Row::new("Sign out").icon(Icon::SignOut, k.l.danger).tint(k.l.danger),
            ];
            if k.group(f, "##account", &rows) == Some(1) {
                self.sign_out();
            }
        } else if k.group(f, "##signinrow", &[Row::new("Sign in").icon(Icon::Person, k.l.accent).chevron()]).is_some() {
            self.open(Page::SignIn);
        }
        k.section(f, "Settings", None);
        let pages = settings_rows(self.device);
        let rows: Vec<Row> = pages
            .iter()
            .map(|p| {
                let (title, icon, c, sub) = match p {
                    Page::Security => ("Account and security", Icon::Person, k.l.accent, "Username, email, password, your data"),
                    Page::Privacy => ("Privacy and safety", Icon::Eye, k.l.success, "Your status, who can reach you, blocked people"),
                    Page::Alerts => ("Notifications", Icon::Bell, k.l.danger, "Which notifications you get"),
                    Page::Appearance => ("Appearance", Icon::Sparkle, k.l.info, "Design, light or dark, text size, motion"),
                    Page::Storage => ("Storage", Icon::Folder, k.l.warning, "The app's data folder and what is in it"),
                    Page::Device => ("This device", Icon::Device, k.l.info, "Editor versions on this computer, and Verify files"),
                    _ => ("About", Icon::Info, GREY, "Version, licences, help"),
                };
                Row::new(title).icon(icon, c).sub(sub).chevron()
            })
            .collect();
        if let Some(i) = k.group(f, "##appsettings", &rows) {
            self.open(pages[i]);
        }
    }

    // ---- Account and security --------------------------------------------------------------------------------------------

    fn security_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let (who, online) = self.account.as_ref().map(|a| (a.username(), a.online())).unwrap_or_default();
        k.section(f, "Username", None);
        k.para(f, &format!("Your unique name (@{}). Friends add you with it.", who), text::BODY - 1.5, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        f.next_width(k.col);
        f.input("##newuser", "New username", &mut self.settings.username, false);
        f.reserve(k.col, space::S);
        let nu = self.settings.username.text();
        if k.button_ex(f, "##changeuser", "Change username", None, Variant::Secondary, nu.trim().len() >= 2 && nu.trim() != who) {
            if let Some(a) = self.account.as_mut() {
                let r = a.change_username(nu.trim());
                if self.say(r) {
                    self.settings.username.clear();
                }
            }
        }
        if online {
            k.section(f, "Email", None);
            k.para(
                f,
                "Used to sign in and to get your account back. A link to confirm goes to the new address first.",
                text::BODY - 1.5,
                k.l.dim,
                0.0,
            );
            f.reserve(k.col, space::S);
            f.next_width(k.col);
            f.input_email("##newemail", "New email address", &mut self.settings.email);
            f.reserve(k.col, space::S);
            let ne = self.settings.email.text();
            if k.button_ex(f, "##changeemail", "Change email", None, Variant::Secondary, ne.contains('@')) {
                if let Some(a) = self.account.as_mut() {
                    let r = a.change_email(ne.trim());
                    if self.say(r) {
                        self.settings.email.clear();
                    }
                }
            }
        }
        k.section(f, "Password", None);
        k.para(f, "At least 8 characters. A mix of letters, numbers and symbols is stronger.", text::BODY - 1.5, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        f.next_width(k.col);
        f.input("##newpw", "New password", &mut self.settings.password, true);
        f.reserve(k.col, space::S);
        f.next_width(k.col);
        f.input("##newpw2", "The new password again", &mut self.settings.password2, true);
        f.reserve(k.col, space::S);
        let (p1, p2) = (self.settings.password.text(), self.settings.password2.text());
        if !p2.is_empty() && p1 != p2 {
            k.label(f, "The two passwords are not the same.");
        }
        if k.button_ex(f, "##changepw", "Change password", None, Variant::Secondary, p1.len() >= 8 && p1 == p2) {
            if let Some(a) = self.account.as_mut() {
                let r = a.change_password(&p1);
                if self.say(r) {
                    self.settings.password.clear();
                    self.settings.password2.clear();
                }
            }
        }
        k.section(f, "Your data", None);
        let rows = [
            Row::new("Download my data")
                .icon(Icon::ArrowUp, k.l.info)
                .sub("One file with your profile, friends, messages you sent, posts and achievements")
                .chevron(),
            Row::new("Delete account").icon(Icon::Trash, k.l.danger).tint(k.l.danger).sub("Your account and data, for good").chevron(),
        ];
        match k.group(f, "##yourdata", &rows) {
            Some(0) => {
                if let Some(a) = self.account.as_mut() {
                    let r = a.export_data(None);
                    self.say(r);
                    self.settings.note = self.status.clone();
                }
            }
            Some(1) => self.open_sheet(Sheet::Delete),
            _ => {}
        }
        if !self.settings.note.is_empty() {
            let m = self.settings.note.clone();
            k.note(f, Icon::Info, k.l.info, &m);
        }
        k.section(f, "This device", None);
        if k.group(f, "##devsignout", &[Row::new("Sign out of this device").icon(Icon::SignOut, k.l.danger).tint(k.l.danger)]).is_some() {
            self.sign_out();
        }
    }

    // ---- Privacy and safety ----------------------------------------------------------------------------------------------

    fn privacy_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let signed_in = self.signed_in();
        let status = self.prefs().online_status as usize;
        let status_sub = "Invisible looks offline to everyone, and you can still chat. Do not disturb mutes message sounds.";
        if let Some(v) = self.choice(f, "##status", "Your status", status_sub, &STATUS_WORDS, status, true) {
            self.settings.prefs.online_status = v as i32;
            let _ = self.launcher.set_setting(STATUS_KEY, &v.to_string());
            if let Some(a) = self.account.as_mut().filter(|a| a.signed_in()) {
                let r = a.set_online_status(v as i32);
                self.say(r);
            }
        }
        k.section(f, "What others see", None);
        let prefs = self.prefs().clone();
        let rows: Vec<(&str, &str, bool, bool)> = PRIVACY_SWITCHES.iter().map(|s| (s.label, s.sub, prefs.get(s.key), true)).collect();
        if let Some(i) = self.switch_group(f, "##privsw", &rows) {
            if let Some((key, v)) = self.settings.prefs.flip(PRIVACY_SWITCHES[i].key) {
                let _ = self.launcher.set_setting(key, v);
            }
        }
        // who can reach me: the account's privacy settings (the server enforces them)
        if signed_in && self.settings.privacy.is_none() && self.read_now() {
            if let Some(a) = self.account.as_mut() {
                let p = a.privacy();
                self.settings.note = if p.saved_on_account == Some(true) { String::new() } else { a.message() };
                self.settings.privacy = Some(p);
                self.settings.blocked = Some(a.blocked());
            }
        }
        k.section(f, "Who can reach you", None);
        let p = self.settings.privacy.unwrap_or_default();
        let can = signed_in && p.saved_on_account == Some(true);
        if !signed_in {
            k.note(f, Icon::Info, k.l.info, "Sign in to keep these on your account. The server then enforces them.");
        } else if !self.settings.note.is_empty() {
            let m = self.settings.note.clone();
            k.note(f, Icon::Info, k.l.warning, &m);
        }
        let reach: Vec<&str> = Reach::ALL.iter().map(|r| r.label()).collect();
        let idx = |r: Reach| Reach::ALL.iter().position(|x| *x == r).unwrap_or(0);
        let mut changed = p;
        if let Some(v) = self.choice(f, "##dm", "Direct messages", "Who can message you.", &reach, idx(p.messages), can) {
            changed.messages = Reach::ALL[v];
        }
        if let Some(v) = self.choice(f, "##calls", "Voice calls", "Who can ring you.", &reach, idx(p.calls), can) {
            changed.calls = Reach::ALL[v];
        }
        let fr = if p.friend_requests == Reach::Nobody { 1 } else { 0 };
        if let Some(v) = self.choice(f, "##freq", "Friend requests", "Who can ask to be your friend.", &["Everyone", "Nobody"], fr, can) {
            changed.friend_requests = if v == 1 { Reach::Nobody } else { Reach::Everyone };
        }
        let online_sub = "Your online time and the game you're in. Blocked people never see it.";
        if let Some(v) = self.choice(f, "##onlinevis", "Who sees when I'm online", online_sub, &reach, idx(p.online_time), can) {
            changed.online_time = Reach::ALL[v];
        }
        let details_sub = "About me, status, favourite game and location. Your name and picture stay public.";
        if let Some(v) = self.choice(f, "##profvis", "Who sees my profile details", details_sub, &reach, idx(p.profile_details), can) {
            changed.profile_details = Reach::ALL[v];
        }
        if changed != p {
            if let Some(a) = self.account.as_mut() {
                let r = a.set_privacy(&changed);
                if self.say(r) {
                    self.settings.privacy = Some(changed);
                }
            }
        }
        k.section(f, "Blocked", None);
        let blocked = self.settings.blocked.clone().unwrap_or_default();
        if blocked.is_empty() {
            let m = if signed_in {
                "You haven't blocked anyone. Block someone from a chat, a post or their profile."
            } else {
                "Sign in to see who you blocked."
            };
            k.note(f, Icon::Block, GREY, m);
        } else {
            let rows: Vec<Row> = blocked
                .iter()
                .map(|b| {
                    let name = if b.name.is_empty() { "Someone".to_string() } else { b.name.clone() };
                    Row::new(name.clone()).avatar(name, None).value("Unblock")
                })
                .collect();
            if let Some(i) = k.group(f, "##blocked", &rows) {
                let r = self.account.as_mut().map(|a| a.unblock(&blocked[i].id));
                if let Some(r) = r {
                    if self.say(r) {
                        self.settings.blocked = self.account.as_mut().map(|a| a.blocked());
                    }
                }
            }
        }
    }

    // ---- Notifications ---------------------------------------------------------------------------------------------------

    fn alerts_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.device == Device::Phone {
            let p = crate::notification_permission();
            k.section(f, "This phone", None);
            let action = match p {
                Permission::NotAsked | Permission::Refused => "Allow",
                Permission::RefusedForGood | Permission::Restricted => "Phone settings",
                Permission::Allowed => "",
            };
            let mut row = Row::new("Notifications from OkaySpace").icon(Icon::Bell, k.l.danger).sub(permission_words(p));
            if !action.is_empty() {
                row = row.value(action).chevron();
            }
            if k.group(f, "##perm", &[row]).is_some() {
                match p {
                    Permission::NotAsked | Permission::Refused => {
                        crate::request_notification_permission();
                    }
                    Permission::RefusedForGood | Permission::Restricted => {
                        crate::open_app_settings();
                    }
                    Permission::Allowed => {}
                }
            }
        }
        k.note(
            f,
            Icon::Info,
            k.l.info,
            "These choices are shared with the OkaySpace launcher on this device. The app itself does not send notifications yet: until it does, what is new collects on the Notifications page.",
        );
        let prefs = self.prefs().clone();
        let master = prefs.get("notify_on");
        let rows: Vec<(&str, &str, bool, bool)> =
            ALERT_SWITCHES.iter().enumerate().map(|(i, s)| (s.label, s.sub, prefs.get(s.key), i == 0 || i == 7 || master)).collect();
        if let Some(i) = self.switch_group(f, "##alerts", &rows) {
            if let Some((key, v)) = self.settings.prefs.flip(ALERT_SWITCHES[i].key) {
                let _ = self.launcher.set_setting(key, v);
            }
        }
    }

    // ---- Appearance ------------------------------------------------------------------------------------------------------

    fn appearance_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let mut a = crate::appearance();
        let before = a.clone();
        k.para(f, "The look every OkaySpace program shares: the launcher and the editor follow it too.", text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        if let Some(v) = self.choice(f, "##scheme", "Light or dark", "", &SCHEMES, a.scheme.clamp(0, 2) as usize, true) {
            a.scheme = v as i32;
        }
        let sizes: Vec<&str> = TEXT_SIZES.iter().map(|t| t.0).collect();
        if let Some(v) = self.choice(f, "##textsize", "Text size", "", &sizes, text_size_index(a.text_size), true) {
            a.text_size = TEXT_SIZES[v].1;
        }
        let rm = [("Reduce motion", "No sliding pages, fades or press animations. The phone\u{2019}s own Reduce Motion setting is not read yet: turn this on to match it.", a.reduce_motion, true)];
        if self.switch_group(f, "##motion", &rm).is_some() {
            a.reduce_motion = !a.reduce_motion;
        }
        k.section(f, "Design", None);
        let names = crate::design_names();
        let rows: Vec<Row> = names
            .iter()
            .map(|n| {
                let r = Row::new(n.clone()).icon(Icon::Sparkle, k.l.accent);
                if *n == a.design {
                    r.value("In use")
                } else {
                    r
                }
            })
            .collect();
        if let Some(i) = k.group(f, "##designs", &rows) {
            a.design = names[i].clone();
        }
        if a != before {
            if let Err(e) = crate::set_appearance(&a) {
                self.status = e.message;
            }
        }
    }

    // ---- Storage -----------------------------------------------------------------------------------------------------------

    fn storage_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let dir = self.launcher.data_dir();
        if self.settings.storage.is_none() {
            if !self.read_now() {
                k.skeleton_rows(f, 2);
                return;
            }
            self.settings.storage = Some(folder_size(&dir, 50_000));
        }
        let (bytes, files, complete) = self.settings.storage.unwrap_or((0, 0, true));
        let total = format!("{}{}", if complete { "" } else { "more than " }, size_words(bytes));
        let games = self.launcher.games().len();
        let downloads = self.launcher.downloads().len();
        let exports = folder_size(&dir.join("exports"), 1000);
        let rows = [
            Row::new("Used by the app").icon(Icon::Folder, k.l.warning).value(total).sub(format!("{} files", files)),
            Row::new("Games").icon(Icon::Gamepad, k.l.success).value(games.to_string()),
            Row::new("Downloads").icon(Icon::ArrowDown, k.l.info).value(downloads.to_string()).chevron(),
            Row::new("Your data downloads").icon(Icon::Person, GREY).value(size_words(exports.0)).sub("Download my data's files"),
        ];
        if k.group(f, "##storage", &rows) == Some(2) {
            self.open(Page::Downloads);
        }
        if exports.1 > 0
            && k.button(f, "##clearexports", "Delete my data downloads", Some(Icon::Trash), Variant::Secondary)
            && std::fs::remove_dir_all(dir.join("exports")).is_ok()
        {
            self.status = "Deleted your data downloads from this device.".into();
            self.settings.storage = None;
        }
        k.note(f, Icon::Info, k.l.info, "The app keeps no cache of its own: what it shows is read from the server when a page opens.");
        k.section(f, "Data folder", None);
        let path = break_path(&dir.display().to_string(), (((k.col - 32.0) / 7.5) as usize).max(20));
        let (x, y) = f.cursor();
        let ph = k.para_height(f, &path, text::BODY - 1.0, k.col - 32.0);
        k.card(f, x, y, k.col, ph + 28.0, false);
        k.para_at(f, x + 16.0, y + 14.0, &path, text::BODY - 1.0, k.l.dim, k.col - 32.0, false);
        f.reserve(k.col, ph + 28.0 + space::M);
    }

    // ---- This device (a PC) ------------------------------------------------------------------------------------------------

    fn device_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.device.has_installs() {
            k.empty(f, "##nodevice", Icon::Device, "Not on this device", "Editor versions are installed on a computer.", None, None);
            return;
        }
        let versions = self.launcher.versions();
        if versions.is_empty() {
            k.empty(f, "##noversions", Icon::Device, "No other editor versions", "The launcher's Versions page installs them.", None, None);
            return;
        }
        k.para(f, "Tap a version to check its files against the release.", text::BODY, k.l.dim, 0.0);
        f.reserve(k.col, space::S);
        let rows: Vec<Row> = versions
            .iter()
            .map(|v| {
                let src = match v.source.as_str() {
                    "kept" => "Kept when the launcher updated",
                    "installed" => "Installed from the Versions page",
                    _ => "Put there by hand",
                };
                Row::new(format!("v{}", v.version)).icon(Icon::Device, k.l.info).sub(src).value("Verify files").chevron()
            })
            .collect();
        if let Some(i) = k.group(f, "##versions", &rows) {
            self.status = match self.launcher.verify(i) {
                Ok(s) => s,
                Err(e) => e.message,
            };
        }
    }

    // ---- About -------------------------------------------------------------------------------------------------------------

    fn about_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let (title, line) = match self.device {
            Device::Web => (
                "OkaySpace, browser test version",
                "The same app as on a phone and a computer, built for the browser. It updates by itself when changes are made.",
            ),
            Device::Phone => ("OkaySpace", "The OkaySpace app: your games, projects, the editor and your account."),
            Device::Desktop => ("OkaySpace", "The same library, projects and account as the OkaySpace launcher, through its own code."),
        };
        let (x, y) = f.cursor();
        f.mark(x + k.col * 0.5, y + 48.0, 80.0);
        f.reserve(k.col, 104.0);
        let tw = k.width(f, title, text::TITLE);
        let (x, y) = f.cursor();
        k.strong(f, x + (k.col - tw) * 0.5, y, title, k.l.text, text::TITLE);
        f.reserve(k.col, 32.0);
        let (x, y) = f.cursor();
        let h = k.para_at(f, x + 16.0, y, line, text::BODY, k.l.dim, k.col - 32.0, true);
        f.reserve(k.col, h + space::L);
        let server = match self.account.as_ref() {
            Some(a) if a.online() => "Online accounts",
            Some(_) => "This device only",
            None => "Not available",
        };
        let rows = [
            Row::new("Version").icon(Icon::Info, GREY).value(crate::engine_version()),
            Row::new("Account server").icon(Icon::Person, k.l.accent).value(server),
            Row::new("Licences").icon(Icon::Text, k.l.info).sub("The fonts the app ships, and their licences").chevron(),
            Row::new("Report a problem").icon(Icon::Flag, k.l.warning).sub("Ask in the forums, with the version above").chevron(),
        ];
        match k.group(f, "##aboutrows", &rows) {
            Some(2) => self.open(Page::Notices),
            Some(3) => {
                let _ = self.nav.go_to(super::nav::Dest::Page(Page::Forums));
                self.opened(Page::Forums);
            }
            _ => {}
        }
        self.updates_section(f); // the app's own updates (updates.rs)
    }

    /// The assets the app ships and their licences (docs/status/THIRD_PARTY.md); the app's code is all our own.
    fn notices_page(&mut self, f: &mut Frame) {
        let k = self.k;
        k.para(
            f,
            "OkaySpace's code is written by the OkaySpace team. The app ships one font made by others, under the licence below.",
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        let rows = [Row::new("Roboto Medium").icon(Icon::Text, k.l.info).sub("Copyright 2011 Google Inc. Apache License, Version 2.0")];
        k.group(f, "##notices", &rows);
        k.note(
            f,
            Icon::Info,
            k.l.info,
            "The full licence text ships with the program in THIRD_PARTY_NOTICES.txt, and at apache.org/licenses/LICENSE-2.0.",
        );
    }

    // ---- the Delete account sheet ------------------------------------------------------------------------------------------

    pub(super) fn delete_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if let Some((ok, words)) = self.delete.result.clone() {
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.danger }, &words);
            if ok {
                self.signin.reset();
                self.social = Default::default();
                self.profile = Default::default();
                self.people = Default::default();
                self.settings = Default::default();
                return k.button(f, "##deldone", "Done", None, Variant::Secondary);
            }
        }
        let who = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        k.note(
            f,
            Icon::Trash,
            k.l.danger,
            "This deletes your account and everything in it: your profile, friends, messages, cloud saves, uploads and sign-in. It cannot be undone.",
        );
        k.label(f, &format!("Type your username ({}) to confirm", who));
        f.next_width(k.col);
        f.input("##typed", "Username", &mut self.delete.typed, false);
        f.reserve(k.col, space::M);
        k.label(f, "Password");
        f.next_width(k.col);
        f.input("##delpass", "Password", &mut self.delete.password, true);
        f.reserve(k.col, space::M);
        f.checkbox("I understand this cannot be undone", &mut self.delete.understood);
        f.reserve(k.col, space::L);
        let ready = self.account.as_ref().is_some_and(|a| self.delete.ready(a));
        if k.button_ex(f, "##dodelete", "Delete my account", Some(Icon::Trash), Variant::Destructive, ready) {
            if let Some(a) = self.account.as_mut() {
                self.delete.submit(a);
            }
            self.haptic(2);
        }
        k.button(f, "##canceldelete", "Cancel", None, Variant::Plain)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::HashMap;

    #[test]
    fn prefs_read_the_launcher_lines_and_keep_its_defaults() {
        let p = Prefs::load(|_| None);
        assert!(p.get("share_presence") && p.get("notify_on") && !p.get("notify_dnd") && p.online_status == 0);
        let file: HashMap<&str, &str> =
            [("share_presence", "0"), ("notify_dnd", "1"), ("online_status", "2"), ("chat_sounds", " 0 ")].into();
        let p = Prefs::load(|k| file.get(k).map(|v| v.to_string()));
        assert!(!p.get("share_presence") && p.get("notify_dnd") && !p.get("chat_sounds") && p.online_status == 2);
        let bad: HashMap<&str, &str> = [("online_status", "7")].into();
        assert_eq!(Prefs::load(|k| bad.get(k).map(|v| v.to_string())).online_status, 0);
        assert!(!p.get("no_such_key"));
    }

    #[test]
    fn a_flip_writes_the_launchers_line_and_reads_back() {
        let mut file: HashMap<String, String> = HashMap::new();
        let mut p = Prefs::load(|k| file.get(k).cloned());
        let (k, v) = p.flip("read_receipts").unwrap();
        file.insert(k.into(), v.into());
        assert_eq!(file.get("read_receipts").map(|s| s.as_str()), Some("0"));
        let (k, v) = p.flip("notify_dnd").unwrap();
        file.insert(k.into(), v.into());
        let again = Prefs::load(|k| file.get(k).cloned());
        assert_eq!(again, p);
        assert!(!again.get("read_receipts") && again.get("notify_dnd"));
        assert!(p.flip("not_a_setting").is_none());
        // every key is the launcher's own name, once
        let mut keys: Vec<&str> = PRIVACY_SWITCHES.iter().chain(ALERT_SWITCHES.iter()).map(|s| s.key).collect();
        keys.sort();
        keys.dedup();
        assert_eq!(keys.len(), PRIVACY_SWITCHES.len() + ALERT_SWITCHES.len());
    }

    #[test]
    fn sizes_and_choices() {
        assert_eq!(size_words(512), "512 bytes");
        assert_eq!(size_words(2048), "2 KB");
        assert_eq!(size_words(3 * 1024 * 1024 / 2), "1.5 MB");
        assert_eq!(text_size_index(1.0), 1);
        assert_eq!(text_size_index(1.3), 3);
        assert_eq!(text_size_index(0.85), 0);
        assert_eq!(permission_words(Permission::Allowed), "Allowed");
        let dir = std::env::temp_dir().join(format!("okay_settings_size_{}", std::process::id()));
        std::fs::create_dir_all(dir.join("a")).unwrap();
        std::fs::write(dir.join("a/x.bin"), [0u8; 100]).unwrap();
        std::fs::write(dir.join("y.bin"), [0u8; 50]).unwrap();
        assert_eq!(folder_size(&dir, 100), (150, 2, true));
        assert!(!folder_size(&dir, 1).2);
        let _ = std::fs::remove_dir_all(&dir);
    }
}
