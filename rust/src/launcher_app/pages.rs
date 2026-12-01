//! The sections' and Profile pages' drawing (OkayUI calls through [`Frame`]); what a button does is one call of the launcher,
//! the account ([`super::forms`]) or the editor ([`super::editor`]).

use super::editor::ADD_KINDS;
use super::forms::SignInState;
use super::nav::{settings_rows, Device, ProfilePage, Section};
use super::{break_path, play_line, App, MARGIN, TOUCH};
use crate::Frame;
use std::path::PathBuf;

/// Accept and Decline side by side, each `w` wide: Some(true) / Some(false) on the frame one was pressed.
fn accept_or_decline(f: &mut Frame, w: f32) -> Option<bool> {
    let mut r = None;
    if f.button_sized("Accept", w, TOUCH) {
        r = Some(true);
    }
    f.same_line();
    if f.button_sized("Decline", w, TOUCH) {
        r = Some(false);
    }
    r
}

impl App {
    /// The width of each of `n` buttons side by side across the page's column (its scroll bar and the gaps left out).
    fn split(&self, n: usize) -> f32 {
        let n = n.max(1) as f32;
        ((self.column - 22.0 - (n - 1.0) * 10.0) / n).floor().max(60.0)
    }

    /// The height of a game's picture: wide and short on a phone, a fixed band on a PC.
    fn art_height(&self, f: &Frame) -> f32 {
        if self.phone {
            ((f.width - 2.0 * MARGIN - 28.0) * 0.45).clamp(120.0, 220.0)
        } else {
            180.0
        }
    }

    fn test_version_card(&mut self, f: &mut Frame) {
        if self.device == Device::Web {
            f.card(
                "##test",
                "Test version",
                Some("This is the browser test version of OkaySpace. It updates by itself when changes are made, and nothing in it is final."),
                None,
                0.0,
                None,
            );
        }
    }

    // ---- Home --------------------------------------------------------------------------------------------------------

    pub(super) fn home(&mut self, f: &mut Frame) {
        self.test_version_card(f);
        let who = self.account.as_ref().filter(|a| a.signed_in()).map(|a| a.username());
        match who {
            Some(u) => {
                self.refresh_social();
                if f.card("##who", &format!("Signed in as {}", u), None, None, 0.0, Some("Your profile")) {
                    self.open(ProfilePage::Main);
                }
                let requests = self.social.incoming().len();
                if self.social.fresh && (requests > 0 || !self.social.invites.is_empty()) {
                    let line = format!(
                        "{} friend request{}, {} invite{}",
                        requests,
                        if requests == 1 { "" } else { "s" },
                        self.social.invites.len(),
                        if self.social.invites.len() == 1 { "" } else { "s" }
                    );
                    if f.card("##social", "Waiting for you", Some(&line), None, 0.0, Some("See them")) {
                        self.open(ProfilePage::Friends);
                    }
                }
            }
            None => {
                if f.card(
                    "##who",
                    "Not signed in",
                    Some("Sign in to see your friends, invites and notifications."),
                    None,
                    0.0,
                    Some("Sign in"),
                ) {
                    self.open(ProfilePage::Main);
                }
            }
        }
        let mut games = self.launcher.games();
        games.retain(|g| g.last_played > 0);
        games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
        if let Some(g) = games.first() {
            f.text("Continue playing");
            f.spacing(6.0);
            let art_h = self.art_height(f);
            if f.card("##recent", &g.title, Some(&play_line(g)), Some(&g.path), art_h, Some("Play")) {
                let all = self.launcher.games();
                if let Some(i) = all.iter().position(|x| x.path == g.path) {
                    self.play(i, &g.title);
                }
            }
        }
        f.text("What's new");
        f.spacing(6.0);
        let news = self.launcher.news();
        if news.is_empty() {
            f.card("##nonews", "No release notes yet", Some("They show here once the launcher has checked for updates."), None, 0.0, None);
        }
        for (i, n) in news.iter().take(8).enumerate() {
            let version = n.line.strip_prefix("What's new in ").unwrap_or(&n.line);
            f.card(&format!("##news{}", i), &n.title, Some(version), None, 0.0, None);
        }
    }

    fn play(&mut self, i: usize, title: &str) {
        self.status = match self.launcher.play(i) {
            Ok(()) => self.launcher.message(),
            Err(e) => format!("Can't play {}: {}", title, e),
        };
    }

    // ---- Games ---------------------------------------------------------------------------------------------------------

    pub(super) fn games(&mut self, f: &mut Frame) {
        let games = self.launcher.games();
        if games.is_empty() {
            let line = if self.device.starts_programs() {
                "Exported games and web games show here, as in the launcher's Library."
            } else {
                "Games on this device show here. Playing them here comes in a later update."
            };
            f.card("##none", "No games yet", Some(line), None, 0.0, None);
        }
        let art_h = self.art_height(f);
        let mut play = None;
        for (i, g) in games.iter().enumerate() {
            let label = if g.web { "Open" } else { "Play" };
            if f.card(&format!("##game{}", i), &g.title, Some(&play_line(g)), Some(&g.path), art_h, Some(label)) {
                play = Some(i);
            }
        }
        if let Some(i) = play {
            self.play(i, &games[i].title);
        }
    }

    // ---- Projects ------------------------------------------------------------------------------------------------------

    pub(super) fn projects(&mut self, f: &mut Frame) {
        let projects = self.launcher.projects();
        if projects.is_empty() {
            f.card("##none", "No projects yet", Some("Projects in the launcher's projects folder show here."), None, 0.0, None);
        }
        let mut open = None;
        for (i, p) in projects.iter().enumerate() {
            let v = if p.version.is_empty() { "Editor version not recorded".to_string() } else { format!("Made with v{}", p.version) };
            if f.card(&format!("##project{}", i), &p.name, Some(&v), None, 0.0, Some("Edit")) {
                open = Some(i);
            }
        }
        if f.button_sized("Start an empty scene", -1.0, TOUCH) {
            self.open_in_editor(None);
        }
        if let Some(i) = open {
            let p = &projects[i];
            self.open_in_editor(Some((p.name.clone(), PathBuf::from(&p.dir))));
        }
    }

    fn open_in_editor(&mut self, project: Option<(String, PathBuf)>) {
        let r = self.editor.open(project.as_ref().map(|(n, d)| (n.as_str(), d.as_path())));
        self.go(Section::Editor);
        if let Err(e) = r {
            self.editor.message = format!("Could not open it: {}", e.message);
        }
    }

    // ---- Editor --------------------------------------------------------------------------------------------------------

    pub(super) fn editor_page(&mut self, f: &mut Frame) {
        if !self.editor.is_open() {
            let line = if self.editor.message.is_empty() {
                "Choose a project to edit, or start with an empty scene.".to_string()
            } else {
                self.editor.message.clone()
            };
            f.card("##noproject", "Nothing open", Some(&line), None, 0.0, None);
            if f.button_sized("Choose a project", -1.0, TOUCH) {
                self.go(Section::Projects);
            }
            f.spacing(6.0);
            if f.button_sized("Start an empty scene", -1.0, TOUCH) {
                self.open_in_editor(None);
            }
            return;
        }
        let title = self.editor.project.as_ref().map(|(n, _)| n.clone()).unwrap_or_else(|| "Empty scene".to_string());
        let line = format!(
            "{} object{}{}",
            self.editor.rows.len(),
            if self.editor.rows.len() == 1 { "" } else { "s" },
            if self.editor.unsaved { " \u{b7} not saved" } else { "" }
        );
        f.card("##scene", &title, Some(&line), None, 0.0, None);
        // The tools: four buttons across the column.
        let bw = self.split(4);
        if f.button_sized("Undo", bw, TOUCH) {
            self.editor.undo();
        }
        f.same_line();
        if f.button_sized("Redo", bw, TOUCH) {
            self.editor.redo();
        }
        f.same_line();
        if f.button_sized("Add", bw, TOUCH) {
            self.adding = !self.adding;
        }
        f.same_line();
        if f.button_sized("Delete", bw, TOUCH) {
            self.editor.delete_selected();
        }
        if self.adding {
            f.spacing(6.0);
            f.text_dim("Add an object:");
            let kw = self.split(3);
            for (i, (kind, label)) in ADD_KINDS.iter().enumerate() {
                if i % 3 != 0 {
                    f.same_line();
                }
                if f.button_sized(label, kw, TOUCH) {
                    self.editor.add(kind);
                    self.adding = false;
                }
            }
        }
        if !self.editor.message.is_empty() {
            f.spacing(4.0);
            let m = self.editor.message.clone();
            f.text_wrapped(&m);
        }
        f.spacing(8.0);
        f.text("Objects");
        f.spacing(4.0);
        if self.editor.rows.is_empty() {
            f.text_dim("No objects yet. Press Add.");
        }
        let mut tap = None;
        for (i, r) in self.editor.rows.iter().enumerate() {
            let selected = self.editor.selected.as_deref() == Some(r.id.as_str());
            f.with_id(i as i32, |f| {
                if f.row(&r.name, selected, 8.0 + 18.0 * r.depth as f32, 44.0) {
                    tap = Some(r.id.clone());
                }
            });
        }
        if let Some(id) = tap {
            self.editor.select(&id);
        }
        f.spacing(10.0);
        if self.editor.project.is_some() && f.button_sized("Save", -1.0, TOUCH) {
            self.editor.save();
        }
        if self.device.starts_programs() {
            if let Some((name, _)) = self.editor.project.clone() {
                f.spacing(6.0);
                if f.button_sized("Open in the full editor", -1.0, TOUCH) {
                    let projects = self.launcher.projects();
                    if let Some(i) = projects.iter().position(|p| p.name == name) {
                        self.status = match self.launcher.open_project(i) {
                            Ok(()) => self.launcher.message(),
                            Err(e) => e.message,
                        };
                    }
                }
            }
        }
        f.spacing(6.0);
        if f.button_sized("Close", -1.0, TOUCH) {
            self.editor.close();
        }
    }

    // ---- Profile -------------------------------------------------------------------------------------------------------

    pub(super) fn profile_page(&mut self, f: &mut Frame) {
        if self.account.is_none() {
            let why = format!("The account could not be opened: {}", self.account_error);
            f.card("##noaccount", "No account", Some(&why), None, 0.0, None);
            return;
        }
        let page = self.nav.page();
        if page.needs_account() && !self.signed_in() {
            self.nav.signed_out();
        }
        match self.nav.page() {
            ProfilePage::Main => {
                if self.signed_in() {
                    self.profile_main(f)
                } else {
                    self.sign_in_page(f)
                }
            }
            ProfilePage::Edit => self.edit_page(f),
            ProfilePage::Friends => self.friends_page(f),
            ProfilePage::Notifications => self.notifications_page(f),
            ProfilePage::Settings => self.settings_page(f),
            ProfilePage::Device => self.device_page(f),
            ProfilePage::Delete => self.delete_page(f),
            ProfilePage::About => self.about_page(f),
        }
    }

    fn sign_in_page(&mut self, f: &mut Frame) {
        self.test_version_card(f);
        let online = self.account.as_ref().is_some_and(|a| a.online());
        let line = if online {
            "Sign in with your OkaySpace account's email and password."
        } else {
            "No account server is set up, so accounts are kept on this device only."
        };
        f.card("##signin", "Sign in", Some(line), None, 0.0, None);
        f.text("Email");
        f.input("##email", "you@example.com", &mut self.signin.email, false);
        f.spacing(6.0);
        f.text("Password");
        let enter = f.input("##password", "Password", &mut self.signin.password, true);
        f.spacing(10.0);
        let pressed = f.button_sized("Sign in", -1.0, TOUCH);
        if let SignInState::Failed(why) = &self.signin.state {
            let why = why.clone();
            f.spacing(6.0);
            f.text_wrapped(&why);
        }
        let _ = enter;
        if pressed {
            if let Some(a) = self.account.as_mut() {
                if self.signin.submit(a) == &SignInState::Done {
                    self.social.fresh = false;
                    self.status = a.message();
                }
            }
        }
        f.spacing(10.0);
        if f.button_sized("Settings", -1.0, TOUCH) {
            self.open(ProfilePage::Settings);
        }
    }

    fn refresh_social(&mut self) {
        if !self.social.fresh {
            if let Some(a) = self.account.as_mut() {
                self.social.refresh(a);
            }
        }
    }

    fn profile_main(&mut self, f: &mut Frame) {
        self.refresh_social();
        if self.profile.loaded.is_none() && self.profile.message.is_empty() {
            if let Some(a) = self.account.as_mut() {
                self.profile.load(a);
            }
        }
        let username = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        let (name, bio, code) = match &self.profile.loaded {
            Some(p) => {
                (if p.display_name.is_empty() { username.clone() } else { p.display_name.clone() }, p.bio.clone(), p.friend_code.clone())
            }
            None => (username.clone(), String::new(), String::new()),
        };
        let mut line = format!("@{}", username);
        if !code.is_empty() {
            line += &format!(" \u{b7} friend code {}", code);
        }
        if !bio.is_empty() {
            line += &format!("\n{}", bio);
        }
        if f.card("##me", &name, Some(&line), None, 0.0, Some("Edit profile")) {
            self.open(ProfilePage::Edit);
        }
        if !self.profile.message.is_empty() && self.profile.loaded.is_none() {
            let m = self.profile.message.clone();
            f.text_wrapped(&m);
        }
        let requests = self.social.incoming().len();
        let friends = self.social.friends.iter().filter(|x| !x.pending).count();
        let fl = format!(
            "{} friend{}{}",
            friends,
            if friends == 1 { "" } else { "s" },
            if requests > 0 {
                format!(" \u{b7} {} request{} waiting", requests, if requests == 1 { "" } else { "s" })
            } else {
                String::new()
            }
        );
        if f.card("##friends", "Friends and invites", Some(&fl), None, 0.0, Some("Friends")) {
            self.open(ProfilePage::Friends);
        }
        let unread = self.social.unread();
        let nl = if unread == 0 { "Nothing new".to_string() } else { format!("{} new", unread) };
        if f.card("##notes", "Notifications", Some(&nl), None, 0.0, Some("Notifications")) {
            self.open(ProfilePage::Notifications);
        }
        if f.button_sized("Settings", -1.0, TOUCH) {
            self.open(ProfilePage::Settings);
        }
    }

    fn edit_page(&mut self, f: &mut Frame) {
        if self.profile.loaded.is_none() {
            if let Some(a) = self.account.as_mut() {
                self.profile.load(a);
            }
        }
        if self.profile.loaded.is_none() {
            let m = format!("The profile could not be read: {}", self.profile.message);
            f.card("##noprofile", "Not available", Some(&m), None, 0.0, None);
            if f.button_sized("Try again", -1.0, TOUCH) {
                self.profile.message.clear();
                self.profile.loaded = None;
            }
            return;
        }
        f.text("Display name");
        f.input("##name", "The name others see", &mut self.profile.name, false);
        f.spacing(6.0);
        f.text("About me");
        f.input("##bio", "A line about you", &mut self.profile.bio, false);
        f.spacing(6.0);
        f.text("Picture (https address)");
        f.input("##avatar", "https://...", &mut self.profile.avatar, false);
        if !self.profile.avatar_ok() {
            f.text_dim("The picture must be an https:// address.");
        }
        f.spacing(10.0);
        let label = if self.profile.changed() { "Save" } else { "Save (nothing changed)" };
        if f.button_sized(label, -1.0, TOUCH) {
            if let Some(a) = self.account.as_mut() {
                self.profile.save(a);
            }
        }
        if !self.profile.message.is_empty() {
            let m = self.profile.message.clone();
            f.spacing(6.0);
            f.text_wrapped(&m);
        }
    }

    fn friends_page(&mut self, f: &mut Frame) {
        self.refresh_social();
        if !self.social.message.is_empty() {
            let m = self.social.message.clone();
            f.text_wrapped(&m);
            f.spacing(6.0);
        }
        // Add a friend.
        let add = self.social.add.get_or_insert_with(|| crate::TextBox::new(64));
        f.text("Add a friend");
        f.input("##add", "Username or friend code", add, false);
        f.spacing(4.0);
        let who = add.text();
        if f.button_sized("Send request", -1.0, TOUCH) && !who.trim().is_empty() {
            if let Some(a) = self.account.as_mut() {
                if self.social.request(a, &who) {
                    if let Some(b) = self.social.add.as_mut() {
                        b.clear();
                    }
                }
            }
        }
        f.spacing(10.0);
        // Requests, with Accept and Decline.
        let incoming: Vec<(i64, String)> = self.social.incoming().iter().map(|x| (x.row, x.name.clone())).collect();
        if !incoming.is_empty() {
            f.text("Requests");
            f.spacing(4.0);
        }
        let mut action: Option<(i64, bool)> = None;
        let half = self.split(2);
        for (row, name) in &incoming {
            f.card(&format!("##req{}", row), name, Some("Wants to be your friend"), None, 0.0, None);
            f.with_id(*row as i32, |f| {
                if let Some(yes) = accept_or_decline(f, half) {
                    action = Some((*row, yes));
                }
            });
            f.spacing(10.0);
        }
        // Invites.
        let invites = self.social.invites.clone();
        if !invites.is_empty() {
            f.text("Game invites");
            f.spacing(4.0);
        }
        let mut answer: Option<(i64, bool)> = None;
        for v in &invites {
            f.card(&format!("##inv{}", v.id), &v.text, Some(&v.sub), None, 0.0, None);
            if v.can_accept {
                f.with_id(1_000_000 + v.id as i32, |f| {
                    if let Some(yes) = accept_or_decline(f, half) {
                        answer = Some((v.id, yes));
                    }
                });
                f.spacing(10.0);
            }
        }
        // Friends.
        f.text("Friends");
        f.spacing(4.0);
        let friends: Vec<crate::Friend> = self.social.friends.iter().filter(|x| !(x.pending && x.incoming)).cloned().collect();
        if friends.is_empty() {
            f.text_dim("No friends yet. Send a request above.");
        }
        for (i, fr) in friends.iter().enumerate() {
            f.card(&format!("##fr{}", i), &fr.name, Some(&fr.line), None, 0.0, None);
        }
        if let Some(a) = self.account.as_mut() {
            if let Some((row, yes)) = action {
                if yes {
                    self.social.accept(a, row);
                } else {
                    self.social.decline(a, row);
                }
            }
            if let Some((id, yes)) = answer {
                self.social.respond(a, id, yes);
            }
        }
        f.spacing(6.0);
        if f.button_sized("Refresh", -1.0, TOUCH) {
            self.social.fresh = false;
        }
    }

    fn notifications_page(&mut self, f: &mut Frame) {
        self.refresh_social();
        let notes = self.social.notifications.clone();
        if notes.is_empty() {
            f.card("##nonotes", "Nothing here", Some("Friend requests, invites and updates show here."), None, 0.0, None);
        }
        let mut open_friends = false;
        for (i, n) in notes.iter().enumerate() {
            let title = if n.read { n.title.clone() } else { format!("{} (new)", n.title) };
            let button = if n.key == "friend-requests" || n.key.starts_with("invite:") { Some("Open") } else { None };
            if f.card(&format!("##n{}", i), &title, Some(&n.body), None, 0.0, button) {
                if let Some(a) = self.account.as_mut() {
                    let _ = a.mark_read(Some(&n.key));
                }
                open_friends = true;
            }
        }
        if !notes.is_empty() {
            let bw = self.split(2);
            if f.button_sized("Mark all read", bw, TOUCH) {
                if let Some(a) = self.account.as_mut() {
                    self.social.mark_all_read(a);
                }
            }
            f.same_line();
            if f.button_sized("Clear all", bw, TOUCH) {
                if let Some(a) = self.account.as_mut() {
                    self.social.clear_all(a);
                }
            }
        }
        if open_friends {
            self.open(ProfilePage::Friends);
        }
    }

    fn settings_page(&mut self, f: &mut Frame) {
        if self.signed_in() {
            let who = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
            f.text("Account");
            f.spacing(4.0);
            if f.card("##acct", &format!("Signed in as {}", who), None, None, 0.0, Some("Sign out")) {
                if let Some(a) = self.account.as_mut() {
                    self.status = match a.sign_out() {
                        Ok(()) => a.message(),
                        Err(e) => e.message,
                    };
                }
                self.signin.reset();
                self.social = Default::default();
                self.profile = Default::default();
                self.nav.signed_out();
            }
            if f.button_sized("Delete account", -1.0, TOUCH) {
                self.open(ProfilePage::Delete);
            }
            f.spacing(10.0);
        }
        for p in settings_rows(self.device) {
            let line = match p {
                ProfilePage::Device => "Editor versions installed on this computer, and Verify files",
                _ => "The app, its data folder and the account server",
            };
            if f.card(&format!("##set{:?}", p), p.title(), Some(line), None, 0.0, Some("Open")) {
                self.open(p);
            }
        }
    }

    fn device_page(&mut self, f: &mut Frame) {
        if !self.device.has_installs() {
            f.card("##nodevice", "Not on this device", Some("Editor versions are installed on a computer."), None, 0.0, None);
            return;
        }
        let versions = self.launcher.versions();
        if versions.is_empty() {
            f.card("##none", "No other editor versions", Some("The launcher's Versions page installs them."), None, 0.0, None);
        }
        let mut verify = None;
        for (i, v) in versions.iter().enumerate() {
            let src = match v.source.as_str() {
                "kept" => "Kept when the launcher updated",
                "installed" => "Installed from the Versions page",
                _ => "Put there by hand",
            };
            if f.card(&format!("##version{}", i), &format!("v{}", v.version), Some(src), None, 0.0, Some("Verify files")) {
                verify = Some(i);
            }
        }
        if let Some(i) = verify {
            self.status = match self.launcher.verify(i) {
                Ok(s) => s,
                Err(e) => e.message,
            };
        }
    }

    fn delete_page(&mut self, f: &mut Frame) {
        if let Some((ok, words)) = self.delete.result.clone() {
            f.card("##outcome", if ok { "Account deleted" } else { "Not deleted" }, Some(&words), None, 0.0, None);
            if ok {
                self.signin.reset();
                self.social = Default::default();
                self.profile = Default::default();
                return;
            }
        }
        let who = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
        f.card(
            "##warn",
            "This deletes your account and everything in it",
            Some("Your profile, friends, messages, cloud saves, uploads and sign-in are removed from the server. It cannot be undone."),
            None,
            0.0,
            None,
        );
        f.text(&format!("Type your username ({}) to confirm", who));
        f.input("##typed", "Username", &mut self.delete.typed, false);
        f.spacing(6.0);
        f.text("Password");
        f.input("##delpass", "Password", &mut self.delete.password, true);
        f.spacing(6.0);
        f.checkbox("I understand this cannot be undone", &mut self.delete.understood);
        f.spacing(10.0);
        let ready = self.account.as_ref().is_some_and(|a| self.delete.ready(a));
        let label = if ready { "Delete my account" } else { "Delete my account (fill in the above)" };
        if f.button_sized(label, -1.0, TOUCH) && ready {
            if let Some(a) = self.account.as_mut() {
                self.delete.submit(a);
            }
        }
    }

    fn about_page(&mut self, f: &mut Frame) {
        let dir = self.launcher.data_dir().display().to_string();
        let per_line = (((f.width.min(760.0) - 2.0 * MARGIN - 40.0) / 7.5) as usize).max(20);
        let (title, line) = match self.device {
            Device::Web => (
                "OkaySpace, browser test version",
                "The same app as on a phone and a computer, built for the browser. It updates by itself when changes are made.",
            ),
            Device::Phone => ("OkaySpace", "The OkaySpace app: your games, projects, the editor and your account."),
            Device::Desktop => {
                ("OkaySpace, Rust app", "The same library, projects and account as the OkaySpace launcher, through its own code.")
            }
        };
        f.card("##app", title, Some(line), None, 0.0, None);
        f.card("##data", "Data folder", Some(&break_path(&dir, per_line)), None, 0.0, None);
        let server = match self.account.as_ref() {
            Some(a) if a.online() => "Online accounts",
            Some(_) => "Accounts on this device only (no server set up)",
            None => "Not available",
        };
        f.card("##server", "Account server", Some(server), None, 0.0, None);
    }
}
