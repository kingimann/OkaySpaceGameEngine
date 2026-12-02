//! The sections', Profile pages' and sheets' drawing, every one made of the same widgets ([`super::kit`]: one button set, one
//! card, one list-row style); what a button does is one call of the launcher, the account ([`super::forms`]) or the editor
//! ([`super::editor`]).

use super::chrome::{split, Sheet, ToastKind};
use super::kit::{Row, Variant};
use super::nav::{Device, Page, Section};
use super::style::{self, radius, space, text, NewsKind};
use super::{play_line, App};
use crate::{Frame, Icon, Rgba};
use std::path::PathBuf;
use std::time::{Duration, SystemTime};

/// "Edited 3 days ago" from the scene file's (else the folder's) last change; "" when it cannot be read.
pub(super) fn edited_line(scene: &str, dir: &str) -> String {
    let when = std::fs::metadata(scene).or_else(|_| std::fs::metadata(dir)).and_then(|m| m.modified()).ok();
    match when.map(|t| SystemTime::now().duration_since(t).unwrap_or(Duration::ZERO)) {
        Some(d) => format!("Edited {}", style::ago(d.as_secs() as i64)),
        None => String::new(),
    }
}

/// A message reads as a success (a green note) or not (an amber one).
fn reads_ok(s: &str) -> bool {
    ToastKind::of(s) == ToastKind::Done
}

/// The first letter as a capital ("one card" -> "One card").
fn capitalise(s: &str) -> String {
    let mut c = s.chars();
    match c.next() {
        Some(f) => f.to_uppercase().collect::<String>() + c.as_str(),
        None => String::new(),
    }
}

impl App {
    /// The page's body (inside its scrolling column).
    pub(super) fn body(&mut self, f: &mut Frame) {
        if self.update_required_screen(f) {
            // this build is no longer supported: only the update (updates.rs)
            f.reserve(self.k.col, space::XXL);
            return;
        }
        self.watch_achievements(); // a game played in the app unlocked one: a toast (achievements.rs)
        if self.nav.section == Section::Messages && !self.signed_in() {
            // the Messages tab signed out: what it is, and the way in
            let k = self.k;
            if k.empty(
                f,
                "##nomessages",
                Icon::Chat,
                "Messages",
                "Sign in to chat with your friends and groups.",
                Some(("Sign in", Icon::Person)),
                None,
            ) == Some(0)
            {
                self.open(Page::SignIn);
            }
            f.reserve(k.col, space::XXL);
            return;
        }
        if self.community_page(f) {
            // Messages, a conversation, the servers, the forums (community.rs)
            f.reserve(self.k.col, space::XXL);
            return;
        }
        if self.market_page(f) {
            // the Marketplace, a listing, the Community showcase, a person's page (marketplace.rs, community_hub.rs)
            f.reserve(self.k.col, space::XXL);
            return;
        }
        if self.nav.page() == Page::SignIn {
            self.sign_in_page(f);
            f.reserve(self.k.col, space::XXL);
            return;
        }
        if self.nav.page() != Page::Main {
            // a page the section opened (Profile's pages; Home opens Notifications and Friends in its own stack too)
            self.profile_page(f);
            f.reserve(self.k.col, space::XXL);
            return;
        }
        match self.nav.section {
            Section::Home => self.home(f),
            Section::Games => self.games(f),
            Section::Create => self.projects(f),
            Section::Messages => {} // its first page is the conversation list (community_page above)
            Section::Profile => self.profile_page(f),
        }
        f.reserve(self.k.col, space::XXL);
    }

    /// The friends, invites and notifications are read once the page has shown its placeholders for a frame (the reading
    /// waits for the server). True when they are there to draw.
    pub(super) fn social_ready(&mut self) -> bool {
        if (self.social.fresh && self.chats.fresh) || !self.signed_in() {
            return true;
        }
        // read on the reading thread (work.rs), the unread count on Home's Messages button, Profile and the tab with it
        (self.social.fresh || self.read_ready(|a| &mut a.social, |s, a| s.refresh(a))) && self.read_chats_now()
    }

    pub(super) fn test_version_card(&mut self, f: &mut Frame) {
        if self.device == Device::Web {
            let k = self.k;
            k.note(
                f,
                Icon::Info,
                k.l.info,
                "This is the browser test version of OkaySpace. It updates by itself when changes are made, and nothing in it is final.",
            );
        }
    }

    // ---- Home --------------------------------------------------------------------------------------------------------

    pub(super) fn home(&mut self, f: &mut Frame) {
        let k = self.k;
        self.test_version_card(f);
        self.update_notice(f); // a new app version, the live config's message (updates.rs)
        self.hero(f);
        if self.signed_in() {
            if !self.social_ready() {
                k.skeleton_rows(f, 1);
            } else {
                let requests = self.social.incoming().len();
                let invites = self.social.invites.len();
                if requests + invites > 0 {
                    let mut parts = Vec::new();
                    if requests > 0 {
                        parts.push(format!("{} friend request{}", requests, if requests == 1 { "" } else { "s" }));
                    }
                    if invites > 0 {
                        parts.push(format!("{} game invite{}", invites, if invites == 1 { "" } else { "s" }));
                    }
                    let row = Row::new("Waiting for you")
                        .icon(Icon::Bell, k.l.warning)
                        .sub(parts.join(", "))
                        .badge(format!("{}", requests + invites), k.l.danger)
                        .chevron();
                    if k.group(f, "##waiting", &[row]).is_some() {
                        self.open(Page::Friends);
                    }
                }
            }
        }
        self.quick_actions(f);
        self.continue_playing(f);
        self.community_rows(f);
        self.market_home_rows(f); // the Community showcase and the Marketplace (marketplace.rs)
        k.section(f, "What's new", None);
        self.content_news(f); // lines that came with the app's content (updates.rs)
        let news = self.launcher.news();
        if news.is_empty() {
            let row = Row::new("No release notes yet").icon(Icon::Sparkle, k.l.accent).sub("They show here after the next update.");
            k.group(f, "##nonews", &[row]);
        } else {
            let rows: Vec<Row> = news
                .iter()
                .take(6)
                .map(|n| {
                    let kind = NewsKind::of(&n.title);
                    let version = n.line.strip_prefix("What's new in ").unwrap_or(&n.line).to_string();
                    Row::new(capitalise(NewsKind::strip(&n.title))).sub(version).badge(kind.label(), kind.color(&k.l))
                })
                .collect();
            k.group(f, "##news", &rows);
        }
    }

    /// Home's top: a card with some depth (the accent fading into the card) and the app's planet at its right. Signed out it
    /// welcomes and has Sign in (the sign-in page); signed in it greets the person and says what is waiting.
    fn hero(&mut self, f: &mut Frame) {
        let k = self.k;
        let (x, y) = f.cursor();
        let w = k.col;
        let signed_in = self.signed_in();
        let pad = space::L;
        let art = 76.0;
        let text_w = w - 2.0 * pad - art - space::M;
        let (title, line) = if signed_in {
            let name = self.display_name();
            let first = name.split_whitespace().next().unwrap_or("").to_string();
            let waiting = if self.social.fresh { self.social.incoming().len() + self.social.invites.len() } else { 0 };
            (
                if first.is_empty() { "Welcome back".to_string() } else { format!("Hi, {}", first) },
                if waiting > 0 {
                    format!("{} thing{} waiting for you.", waiting, if waiting == 1 { " is" } else { "s are" })
                } else {
                    "Play something, or make something new.".to_string()
                },
            )
        } else {
            ("Welcome to OkaySpace".to_string(), "Sign in to see your friends, messages and games anywhere.".to_string())
        };
        let title = style::fit(&title, text_w, |t| f.measure(t, text::TITLE).0);
        let lh = k.para_height(f, &line, text::BODY - 1.0, text_w);
        let button = if signed_in { 0.0 } else { space::M + 40.0 };
        let h = (pad + 30.0 + lh + button + pad).max(art + 2.0 * pad);
        // the surface: rounded caps in the two colours and the fade between them
        let top = k.l.accent.mix(k.l.card, 0.62);
        let bottom = k.l.card;
        let r = radius::LARGE;
        f.fill_rect(x, y, w, 2.0 * r, top, r);
        f.fill_rect(x, y + h - 2.0 * r, w, 2.0 * r, bottom, r);
        f.gradient(x, y + r, w, h - 2.0 * r, top, bottom);
        f.stroke_rect(x, y, w, h, k.l.line, r, 1.0);
        f.mark(x + w - pad - art * 0.5, y + h * 0.5, art);
        k.strong(f, x + pad, y + pad, &title, k.l.text, text::TITLE);
        k.para_at(f, x + pad, y + pad + 30.0, &line, text::BODY - 1.0, k.l.dim, text_w, false);
        if !signed_in {
            let by = y + pad + 30.0 + lh + space::M;
            if k.button_at(f, "##herosignin", x + pad, by, 132.0, 40.0, "Sign in", Some(Icon::Person), Variant::Primary, true) {
                self.open(Page::SignIn);
            }
        }
        f.reserve(w, h + space::M);
    }

    /// Home's quick actions: four tiles across (a new project from a template, the last project, the games, Messages), each a coloured icon over
    /// its name.
    fn quick_actions(&mut self, f: &mut Frame) {
        let k = self.k;
        let projects = self.launcher.projects();
        let last = projects.first().cloned();
        let tiles: [(Icon, &str, Rgba); 4] = [
            (Icon::Plus, "New project", k.l.accent),
            (Icon::Pencil, if last.is_some() { "Last project" } else { "Create" }, k.l.info),
            (Icon::Gamepad, "Games", k.l.success),
            (Icon::Chat, "Messages", k.l.warning),
        ];
        let (x, y) = f.cursor();
        let tw = split(k.col, tiles.len());
        let th = 84.0;
        let mut tapped = None;
        for (i, (icon, label, c)) in tiles.iter().enumerate() {
            let tx = x + i as f32 * (tw + space::S);
            let hit = k.hit(f, &format!("##quick{}", i), tx, y, tw, th);
            k.card(f, tx, y, tw, th, hit.held);
            let mid = tx + tw * 0.5;
            f.fill_circle(mid, y + 30.0, 20.0, c.alpha(0.2));
            f.icon(*icon, mid, y + 30.0, 20.0, *c);
            let t = style::fit(label, tw - 8.0, |s| f.measure(s, text::CAPTION).0);
            let lw = k.width(f, &t, text::CAPTION);
            f.draw_text(mid - lw * 0.5, y + 58.0, &t, k.l.text, text::CAPTION);
            if hit.pressed {
                tapped = Some(i);
            }
        }
        f.reserve(k.col, th + space::S);
        match tapped {
            Some(0) => self.open_sheet(Sheet::NewScene),
            Some(1) => match last {
                Some(p) => self.open_in_editor(Some((p.name.clone(), PathBuf::from(&p.dir)))),
                None => self.go(Section::Create),
            },
            Some(2) => self.go(Section::Games),
            Some(_) if self.signed_in() => self.go(Section::Messages),
            Some(_) => self.open(Page::SignIn),
            None => {}
        }
    }

    /// The games played last, as a row of covers that scrolls sideways with a finger.
    fn continue_playing(&mut self, f: &mut Frame) {
        let k = self.k;
        let mut games = self.launcher.games();
        games.retain(|g| g.last_played > 0);
        games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
        games.truncate(8);
        if games.is_empty() {
            return;
        }
        k.section(f, "Continue playing", None);
        let (x, y) = f.cursor();
        let cw = if self.phone { 164.0 } else { 196.0 };
        let ch = (cw * 0.66f32).round();
        let h = ch + 54.0;
        let total = games.len() as f32 * (cw + space::M) - space::M;
        let most = (total - k.col).max(0.0);
        let (px, py, down) = f.pointer();
        let inside = px >= x && px <= x + k.col && py >= y && py <= y + h;
        if down && !self.prev_down && inside && !k.blocked {
            self.shelf_drag = Some((px, self.shelf_x));
            self.shelf_moved = false;
        }
        if let Some((p0, s0)) = self.shelf_drag {
            if down {
                if (px - p0).abs() > 8.0 {
                    self.shelf_moved = true;
                }
                self.shelf_x = (s0 - (px - p0)).clamp(0.0, most);
            } else {
                self.shelf_drag = None;
            }
        }
        self.shelf_x = self.shelf_x.clamp(0.0, most);
        let mut play = None;
        let moved = self.shelf_moved;
        let shelf_x = self.shelf_x;
        let white = Rgba::rgb(255, 255, 255);
        f.clipped(x - 16.0, y - 4.0, k.col + 32.0, h + 8.0, |f| {
            for (i, g) in games.iter().enumerate() {
                let cx = x + i as f32 * (cw + space::M) - shelf_x;
                if cx > x + k.col + 16.0 || cx + cw < x - 16.0 {
                    continue;
                }
                let hit = k.hit(f, &format!("##shelf{}", i), cx, y, cw, h);
                let lift = if hit.held && !moved { 2.0 } else { 0.0 };
                f.cover(&g.path, &g.title, cx + lift, y + lift, cw - 2.0 * lift, ch - 2.0 * lift, radius::MEDIUM);
                f.fill_circle(cx + cw - 22.0, y + ch - 22.0, 15.0, Rgba::rgba(0, 0, 0, 130));
                f.icon(Icon::Play, cx + cw - 21.0, y + ch - 22.0, 14.0, white);
                let t = style::fit(&g.title, cw - 4.0, |s| f.measure(s, text::BODY).0);
                k.strong(f, cx + 2.0, y + ch + 8.0, &t, k.l.text, text::BODY);
                let l = style::fit(&play_line(g), cw - 4.0, |s| f.measure(s, text::CAPTION).0);
                f.draw_text(cx + 2.0, y + ch + 30.0, &l, k.l.dim, text::CAPTION);
                if hit.pressed && !moved {
                    play = Some(g.clone());
                }
            }
        });
        f.reserve(k.col, h + space::S);
        if let Some(g) = play {
            let all = self.launcher.games();
            if let Some(i) = all.iter().position(|x| x.path == g.path) {
                self.play(i, &g.title);
            }
        }
    }

    fn play(&mut self, i: usize, title: &str) {
        self.haptic(0);
        self.status = match self.launcher.play(i) {
            Ok(()) => self.launcher.message(),
            Err(e) => format!("Can't play {}: {}", title, e),
        };
    }

    // ---- Games ---------------------------------------------------------------------------------------------------------

    pub(super) fn games(&mut self, f: &mut Frame) {
        let k = self.k;
        let market = Row::new("Marketplace").icon(Icon::Cube, k.l.accent).sub("Games and assets people share, free").chevron();
        let servers = Row::new("Servers").icon(Icon::Server, k.l.success).sub("Join a game someone is hosting").chevron();
        match k.group(f, "##servers", &[market, servers]) {
            Some(0) => self.open(Page::Marketplace),
            Some(_) => self.open(Page::Servers),
            None => {}
        }
        let games = self.launcher.games();
        if games.is_empty() {
            let line = if self.device.starts_programs() {
                "Exported games and web games show here, as in the launcher's Library."
            } else {
                "Games on this device show here. Playing them here comes in a later update."
            };
            if k.empty(f, "##nogames", Icon::Gamepad, "No games yet", line, Some(("Look again", Icon::Refresh)), None) == Some(0) {
                self.refresh_all();
            }
            return;
        }
        let (x, y) = f.cursor();
        f.next_width(k.col);
        f.input("##search", "Search your games", &mut self.search, false);
        if self.search.is_empty() {
            f.icon(Icon::Search, x + k.col - 22.0, y + 23.0, 18.0, k.l.faint);
        }
        f.reserve(k.col, space::S);
        let q = self.search.text().trim().to_lowercase();
        let shown: Vec<(usize, &crate::Game)> =
            games.iter().enumerate().filter(|(_, g)| q.is_empty() || g.title.to_lowercase().contains(&q)).collect();
        if shown.is_empty() {
            let line = format!("No game's name has \u{201c}{}\u{201d} in it.", self.search.text().trim());
            if k.empty(f, "##nomatch", Icon::Search, "No matches", &line, None, Some("Clear the search")) == Some(1) {
                self.search.clear();
            }
            return;
        }
        let cols = if k.col > 600.0 { 3 } else { 2 };
        let cw = split(k.col, cols);
        let ch = (cw * 0.62).round();
        let h = ch + 60.0;
        let mut play = None;
        let (_, top) = f.cursor();
        for (n, (i, g)) in shown.iter().enumerate() {
            let (col, row) = (n % cols, n / cols);
            let (cx, cy) = (x + col as f32 * (cw + space::S), top + row as f32 * (h + space::M));
            let hit = k.hit(f, &format!("##game{}", i), cx, cy, cw, h);
            k.card(f, cx, cy, cw, h, hit.held);
            f.cover(&g.path, &g.title, cx, cy, cw, ch, radius::LARGE);
            f.fill_rect(cx, cy + ch - radius::LARGE, cw, radius::LARGE, if hit.held { k.l.card_pressed } else { k.l.card }, 0.0);
            let tapped_play = k.icon_button(
                f,
                &format!("##play{}", i),
                cx + cw - 30.0,
                cy + ch - 24.0,
                40.0,
                Icon::Play,
                k.l.on_accent,
                Some(k.l.accent),
                true,
            );
            let t = style::fit(&g.title, cw - 60.0, |s| f.measure(s, text::BODY).0);
            k.strong(f, cx + 12.0, cy + ch + 6.0, &t, k.l.text, text::BODY);
            let l = style::fit(&play_line(g), cw - 24.0, |s| f.measure(s, text::CAPTION).0);
            f.draw_text(cx + 12.0, cy + ch + 30.0, &l, k.l.dim, text::CAPTION);
            if hit.pressed || tapped_play {
                play = Some(*i);
            }
        }
        let rows = shown.len().div_ceil(cols);
        f.reserve(k.col, rows as f32 * (h + space::M));
        if let Some(i) = play {
            self.play(i, &games[i].title);
        }
    }

    // ---- Projects: editor/start.rs (the start screen for making games) ----------------------------------------------------

    // ---- Profile -------------------------------------------------------------------------------------------------------

    /// A request or an invite: who, what, and Accept and Decline under it. Some(true) / Some(false) when one was tapped.
    fn answer_card(&mut self, f: &mut Frame, id: &str, name: &str, title: &str, line: &str) -> Option<bool> {
        let k = self.k;
        let (x, y) = f.cursor();
        let h = 66.0 + 44.0 + 14.0;
        k.card(f, x, y, k.col, h, false);
        k.avatar(f, x + 36.0, y + 33.0, 20.0, name);
        let t = style::fit(title, k.col - 90.0, |s| f.measure(s, text::HEADLINE - 1.0).0);
        k.strong(f, x + 68.0, y + 14.0, &t, k.l.text, text::HEADLINE - 1.0);
        let l = style::fit(line, k.col - 90.0, |s| f.measure(s, text::BODY - 1.5).0);
        f.draw_text(x + 68.0, y + 37.0, &l, k.l.dim, text::BODY - 1.5);
        let bw = split(k.col - 32.0, 2);
        let mut r = None;
        if k.button_at(f, &format!("{}a", id), x + 16.0, y + 66.0, bw, 44.0, "Accept", Some(Icon::Check), Variant::Primary, true) {
            r = Some(true);
        }
        if k.button_at(f, &format!("{}d", id), x + 16.0 + bw + space::S, y + 66.0, bw, 44.0, "Decline", None, Variant::Secondary, true) {
            r = Some(false);
        }
        f.reserve(k.col, h + space::M);
        r
    }

    pub(super) fn friends_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.social_ready() {
            k.section(f, "Friends", None);
            k.skeleton_rows(f, 4);
            return;
        }
        let read_error = self.social.read_error.clone();
        if !read_error.is_empty() && self.social.friends.is_empty() && self.social.invites.is_empty() {
            // nothing read yet and the server failed: not "No friends yet"
            if k.read_failed(f, "##friendsfail", "Couldn't load your friends", &read_error, false) {
                self.social.fresh = false;
            }
            return;
        }
        if !read_error.is_empty() {
            k.read_failed(f, "##friendsfail", "Couldn't load your friends", &read_error, true);
        } else if !self.social.message.is_empty() {
            let m = self.social.message.clone();
            let ok = reads_ok(&m);
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.warning }, &m);
        }
        k.label(f, "Add a friend");
        let add = self.social.add.get_or_insert_with(|| crate::TextBox::new(64));
        f.next_width(k.col);
        f.input("##add", "Username or friend code", add, false);
        let who = add.text();
        f.reserve(k.col, space::S);
        if k.button_ex(f, "##sendreq", "Send request", Some(Icon::Plus), Variant::Tonal, !who.trim().is_empty()) {
            if let Some(a) = self.account.as_mut() {
                if self.social.request(a, &who) {
                    if let Some(b) = self.social.add.as_mut() {
                        b.clear();
                    }
                    self.haptic(1);
                }
            }
        }
        let incoming: Vec<(i64, String)> = self.social.incoming().iter().map(|x| (x.row, x.name.clone())).collect();
        if !incoming.is_empty() {
            k.section(f, "Requests", None);
        }
        let mut action: Option<(i64, bool)> = None;
        for (row, name) in &incoming {
            if let Some(yes) = self.answer_card(f, &format!("##req{}", row), name, name, "Wants to be your friend") {
                action = Some((*row, yes));
            }
        }
        let invites = self.social.invites.clone();
        if !invites.is_empty() {
            k.section(f, "Game invites", None);
        }
        let mut answer: Option<(i64, bool)> = None;
        for v in &invites {
            if v.can_accept {
                let who = v.text.split_whitespace().next().unwrap_or("?").to_string();
                if let Some(yes) = self.answer_card(f, &format!("##inv{}", v.id), &who, &v.text, &v.sub) {
                    answer = Some((v.id, yes));
                }
            } else {
                k.group(f, &format!("##invrow{}", v.id), &[Row::new(v.text.clone()).icon(Icon::Gamepad, k.l.success).sub(v.sub.clone())]);
            }
        }
        k.section(f, "Friends", None);
        let friends: Vec<crate::Friend> = self.social.friends.iter().filter(|x| !(x.pending && x.incoming)).cloned().collect();
        if friends.is_empty() {
            k.note(f, Icon::Friends, k.l.accent, "No friends yet. Send a request above.");
        } else {
            let rows: Vec<Row> = friends
                .iter()
                .map(|fr| {
                    let r = Row::new(fr.name.clone()).avatar(fr.name.clone(), Some(fr.online)).sub(fr.line.clone());
                    if fr.pending {
                        r
                    } else {
                        r.chevron()
                    }
                })
                .collect();
            // a friend's row opens their profile (Message, and the rest, are there)
            if let Some(i) = k.group(f, "##friends", &rows) {
                if !friends[i].pending {
                    let who = friends[i].username.clone();
                    self.open_person(&who, true);
                }
            }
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
        if k.button(f, "##refreshfriends", "Refresh", Some(Icon::Refresh), Variant::Plain) {
            self.social.fresh = false;
        }
    }

    pub(super) fn notifications_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.social_ready() {
            k.skeleton_rows(f, 4);
            return;
        }
        let notes = self.social.notifications.clone();
        let read_error = self.social.read_error.clone();
        if !read_error.is_empty() {
            if k.read_failed(f, "##notesfail", "Couldn't load your notifications", &read_error, !notes.is_empty()) {
                self.social.fresh = false;
            }
            if notes.is_empty() {
                return;
            }
        }
        if notes.is_empty() {
            k.empty(f, "##nonotes", Icon::Bell, "Nothing here", "Friend requests, invites and updates show here.", None, None);
            return;
        }
        let rows: Vec<Row> = notes
            .iter()
            .map(|n| {
                let actionable = n.key == "friend-requests" || n.key.starts_with("invite:");
                let (icon, c) = if n.key == "friend-requests" {
                    (Icon::Friends, k.l.accent)
                } else if n.key.starts_with("invite:") {
                    (Icon::Gamepad, k.l.success)
                } else {
                    (Icon::Bell, k.l.info)
                };
                let mut r = Row::new(n.title.clone()).icon(icon, c).sub(n.body.clone());
                r.dot = !n.read;
                r.chevron = actionable;
                r
            })
            .collect();
        if let Some(i) = k.group(f, "##notes", &rows) {
            let n = &notes[i];
            if n.key == "friend-requests" || n.key.starts_with("invite:") {
                if let Some(a) = self.account.as_mut() {
                    let _ = a.mark_read(Some(&n.key));
                }
                self.open(Page::Friends);
                return;
            }
        }
        match k.button_pair(
            f,
            "##noteacts",
            ("Mark all read", Some(Icon::Check), Variant::Secondary),
            ("Clear all", Some(Icon::Trash), Variant::Destructive),
        ) {
            Some(0) => {
                if let Some(a) = self.account.as_mut() {
                    self.social.mark_all_read(a);
                }
            }
            Some(_) => {
                if let Some(a) = self.account.as_mut() {
                    self.social.clear_all(a);
                }
            }
            None => {}
        }
    }

    // ---- sheets ---------------------------------------------------------------------------------------------------------

    /// A sheet's content (at the cursor, the sheet's column wide). True when it should close.
    pub(super) fn sheet_body(&mut self, f: &mut Frame, s: Sheet) -> bool {
        match s {
            Sheet::NewScene => self.new_project_sheet(f),
            Sheet::AddObject => self.editor_add_sheet(f),
            Sheet::EditorMore => self.editor_more_sheet(f),
            Sheet::EditorChoice => self.editor_choice_sheet(f),
            Sheet::Delete => self.delete_sheet(f),
            Sheet::Actions => self.actions_sheet(f),
            Sheet::Report => self.report_sheet(f),
            Sheet::Cloud(c) => self.cloud_sheet(f, c),
            Sheet::Message => self.message_sheet(f),
            Sheet::ChatOptions => self.chat_options_sheet(f),
            Sheet::Members => self.members_sheet(f),
            Sheet::Rename => self.rename_sheet(f),
            Sheet::NewChat => self.new_chat_sheet(f),
            Sheet::Attach => self.attach_sheet(f),
            Sheet::Forward => self.forward_sheet(f),
            Sheet::MessageInfo => self.message_info_sheet(f),
            Sheet::Stickers => self.sticker_sheet(f),
            Sheet::SendLater => self.send_later_sheet(f),
            Sheet::Scheduled => self.scheduled_sheet(f),
            Sheet::ChatRow => self.chat_row_sheet(f),
        }
    }
    // the Delete account sheet: settings.rs
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn edited_lines() {
        let dir = std::env::temp_dir().join(format!("okay_edited_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let scene = dir.join("main.scene");
        std::fs::write(&scene, "{}").unwrap();
        assert_eq!(edited_line(&scene.to_string_lossy(), &dir.to_string_lossy()), "Edited just now");
        assert_eq!(edited_line("/no/such/file", "/no/such/dir"), "");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
