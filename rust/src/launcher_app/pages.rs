//! The sections', Profile pages' and sheets' drawing, every one made of the same widgets ([`super::kit`]: one button set, one
//! card, one list-row style); what a button does is one call of the launcher, the account ([`super::forms`]) or the editor
//! ([`super::editor`]).

use super::chrome::{split, Sheet, ToastKind};
use super::editor::ADD_KINDS;
use super::kit::{Row, Variant};
use super::nav::{settings_rows, Device, Page, Section};
use super::style::{self, radius, space, text, NewsKind};
use super::{break_path, play_line, App};
use crate::{Frame, Icon, Rgba};
use std::path::PathBuf;
use std::time::{Duration, SystemTime};

/// "Edited 3 days ago" from the scene file's (else the folder's) last change; "" when it cannot be read.
fn edited_line(scene: &str, dir: &str) -> String {
    let when = std::fs::metadata(scene).or_else(|_| std::fs::metadata(dir)).and_then(|m| m.modified()).ok();
    match when.map(|t| SystemTime::now().duration_since(t).unwrap_or(Duration::ZERO)) {
        Some(d) => format!("Edited {}", style::ago(d.as_secs() as i64)),
        None => String::new(),
    }
}

/// An object kind's tile colour in the Editor's list.
fn kind_color(i: Icon, l: &style::Look) -> Rgba {
    match i {
        Icon::Camera => l.info,
        Icon::Light => l.warning,
        Icon::Cube | Icon::Sphere => l.accent,
        Icon::Sprite => l.success,
        Icon::Audio => Rgba::rgb(232, 120, 72),
        Icon::Text => Rgba::rgb(150, 110, 230),
        Icon::Folder => Rgba::rgb(120, 128, 146),
        _ => Rgba::rgb(96, 100, 112),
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

const GREY: Rgba = Rgba::rgb(120, 128, 146);

impl App {
    /// The page's body (inside its scrolling column).
    pub(super) fn body(&mut self, f: &mut Frame) {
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
            Section::Projects => self.projects(f),
            Section::Editor => self.editor_page(f),
            Section::Profile => self.profile_page(f),
        }
        f.reserve(self.k.col, space::XXL);
    }

    /// The friends, invites and notifications are read once the page has shown its placeholders for a frame (the reading
    /// waits for the server). True when they are there to draw.
    fn social_ready(&mut self) -> bool {
        if self.social.fresh || !self.signed_in() {
            return true;
        }
        if !self.read_now() {
            return false;
        }
        if let Some(a) = self.account.as_mut() {
            self.social.refresh(a);
            self.chats.refresh(a); // the unread count on Home's Messages button, Profile and the tab
        }
        true
    }

    fn test_version_card(&mut self, f: &mut Frame) {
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

    /// Home's quick actions: four tiles across (a new scene, the last project, the games, Messages), each a coloured icon over
    /// its name.
    fn quick_actions(&mut self, f: &mut Frame) {
        let k = self.k;
        let projects = self.launcher.projects();
        let last = projects.first().cloned();
        let tiles: [(Icon, &str, Rgba); 4] = [
            (Icon::Plus, "New scene", k.l.accent),
            (Icon::Folder, if last.is_some() { "Last project" } else { "Projects" }, k.l.info),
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
                None => self.go(Section::Projects),
            },
            Some(2) => self.go(Section::Games),
            Some(_) if self.signed_in() => self.open(Page::Messages),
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

    // ---- Projects ------------------------------------------------------------------------------------------------------

    pub(super) fn projects(&mut self, f: &mut Frame) {
        let k = self.k;
        let projects = self.launcher.projects();
        if projects.is_empty() {
            if k.empty(
                f,
                "##noprojects",
                Icon::Folder,
                "No projects yet",
                "Projects in the launcher's projects folder show here. You can try ideas in an empty scene now.",
                Some(("Start an empty scene", Icon::Plus)),
                None,
            ) == Some(0)
            {
                self.open_in_editor(None);
            }
            return;
        }
        if k.button(f, "##newscene", "New scene", Some(Icon::Plus), Variant::Primary) {
            self.open_sheet(Sheet::NewScene);
        }
        k.section(f, "Your projects", None);
        let rows: Vec<Row> = projects
            .iter()
            .map(|p| {
                let v = if p.version.is_empty() { String::new() } else { format!("v{}", p.version) };
                let edited = edited_line(&p.scene, &p.dir);
                let sub = match (edited.is_empty(), v.is_empty()) {
                    (false, false) => format!("{} \u{b7} {}", edited, v),
                    (false, true) => edited,
                    (true, false) => format!("Made with {}", v),
                    (true, true) => "Editor version not recorded".into(),
                };
                Row::new(p.name.clone()).thumb(p.scene.clone()).sub(sub).chevron()
            })
            .collect();
        if let Some(i) = k.group(f, "##projects", &rows) {
            let p = &projects[i];
            self.open_in_editor(Some((p.name.clone(), PathBuf::from(&p.dir))));
        }
    }

    fn open_in_editor(&mut self, project: Option<(String, PathBuf)>) {
        let r = self.editor.open(project.as_ref().map(|(n, d)| (n.as_str(), d.as_path())));
        self.go(Section::Editor);
        self.haptic(0);
        if let Err(e) = r {
            self.editor.message = format!("Could not open it: {}", e.message);
        }
    }

    // ---- Editor --------------------------------------------------------------------------------------------------------

    /// What the editor said after an action, as a toast.
    fn editor_said(&mut self) {
        if !self.editor.message.is_empty() {
            self.status = std::mem::take(&mut self.editor.message);
        }
    }

    pub(super) fn editor_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.editor.is_open() {
            let line = if self.editor.message.is_empty() {
                "Choose a project to edit, or start with an empty scene.".to_string()
            } else {
                self.editor.message.clone()
            };
            match k.empty(
                f,
                "##noproject",
                Icon::Pencil,
                "Nothing open",
                &line,
                Some(("Choose a project", Icon::Folder)),
                Some("Start an empty scene"),
            ) {
                Some(0) => self.go(Section::Projects),
                Some(_) => self.open_in_editor(None),
                None => {}
            }
            return;
        }
        // the scene's card
        let title = self.editor.project.as_ref().map(|(n, _)| n.clone()).unwrap_or_else(|| "Empty scene".to_string());
        let n = self.editor.rows.len();
        let line = format!("{} object{}", n, if n == 1 { "" } else { "s" });
        let (x, y) = f.cursor();
        k.card(f, x, y, k.col, 72.0, false);
        k.tile(f, x + 16.0, y + 18.0, 36.0, Icon::Cube, k.l.accent);
        let (badge, bc) = if self.editor.project.is_none() {
            ("Not a project", k.l.dim)
        } else if self.editor.unsaved {
            ("Not saved", k.l.warning)
        } else {
            ("Saved", k.l.success)
        };
        let bw = k.badge_width(f, badge);
        let t = style::fit(&title, k.col - 64.0 - bw - 28.0, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, x + 64.0, y + 15.0, &t, k.l.text, text::HEADLINE);
        f.draw_text(x + 64.0, y + 40.0, &line, k.l.dim, text::BODY - 1.5);
        k.badge(f, x + k.col - 16.0 - bw, y + 25.0, badge, bc);
        f.reserve(k.col, 72.0 + space::S);
        // the toolbar: icon buttons with their words under them
        let (x, y) = f.cursor();
        let th = 70.0;
        k.card(f, x, y, k.col, th, false);
        let tools: [(Icon, &str, bool); 5] = [
            (Icon::Undo, "Undo", self.editor.can_undo),
            (Icon::Redo, "Redo", self.editor.can_redo),
            (Icon::Plus, "Add", true),
            (Icon::Trash, "Delete", self.editor.selected.is_some()),
            (Icon::Save, "Save", self.editor.project.is_some()),
        ];
        let tw = k.col / tools.len() as f32;
        let mut pressed = None;
        for (i, (icon, label, on)) in tools.iter().enumerate() {
            let cx = x + tw * (i as f32 + 0.5);
            let c = match i {
                2 => k.l.on_accent,
                3 => k.l.danger,
                _ => k.l.text,
            };
            let hit = if *on { k.hit(f, &format!("##tool{}", i), cx - tw * 0.5, y, tw, th) } else { Default::default() };
            if i == 2 {
                f.fill_circle(cx, y + 25.0, 18.0, if hit.held { k.l.accent_pressed } else { k.l.accent });
            } else if hit.held {
                f.fill_circle(cx, y + 25.0, 18.0, k.l.fill_pressed);
            }
            f.icon(*icon, cx, y + 25.0, 20.0, if *on { c } else { k.l.faint });
            let lw = k.width(f, label, 11.5);
            f.draw_text(cx - lw * 0.5, y + 49.0, label, if *on { k.l.dim } else { k.l.faint }, 11.5);
            if hit.pressed {
                pressed = Some(i);
            }
        }
        f.reserve(k.col, th + space::S);
        match pressed {
            Some(0) => {
                self.editor.undo();
                self.editor_said();
            }
            Some(1) => {
                self.editor.redo();
                self.editor_said();
            }
            Some(2) => self.open_sheet(Sheet::AddObject),
            Some(3) => {
                self.editor.delete_selected();
                self.editor_said();
            }
            Some(4) => {
                self.editor.save();
                self.editor_said();
            }
            _ => {}
        }
        if !self.editor.message.is_empty() {
            self.editor_said();
        }
        // the objects
        k.section(f, "Objects", None);
        if self.editor.rows.is_empty() {
            k.note(f, Icon::Info, k.l.info, "No objects yet. Press Add.");
        } else {
            let rows: Vec<Row> = self
                .editor
                .rows
                .iter()
                .map(|r| {
                    let mut row = Row::new(r.name.clone()).icon(r.icon, kind_color(r.icon, &k.l));
                    row.indent = 20.0 * r.depth as f32;
                    row.compact = true;
                    row.selected = self.editor.selected.as_deref() == Some(r.id.as_str());
                    row
                })
                .collect();
            if let Some(i) = k.group(f, "##objects", &rows) {
                let id = self.editor.rows[i].id.clone();
                self.editor.select(&id);
            }
        }
        if self.device.starts_programs() {
            if let Some((name, _)) = self.editor.project.clone() {
                if k.button(f, "##full", "Open in the full editor", Some(Icon::External), Variant::Secondary) {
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
        if k.button(f, "##closeeditor", "Close", None, Variant::Plain) {
            self.editor.close();
        }
    }

    // ---- Profile -------------------------------------------------------------------------------------------------------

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
            Page::Settings | Page::Delete => self.settings_page(f),
            Page::Device => self.device_page(f),
            Page::About => self.about_page(f),
            _ => {} // Messages, the servers and the forums: community.rs (App::community_page)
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
        if k.group(f, "##outsettings", &[Row::new("Settings").icon(Icon::Gear, GREY).chevron()]).is_some() {
            self.open(Page::Settings);
        }
    }

    fn sign_out(&mut self) {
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

    fn profile_main(&mut self, f: &mut Frame) {
        let k = self.k;
        let ready = self.social_ready();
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
        // the profile's card: avatar, name, @handle, friend code, about me, Edit profile
        let (x, y) = f.cursor();
        let w = k.col;
        let bio_h = k.para_height(f, &bio, text::BODY, w - 48.0);
        let h = 24.0
            + 88.0
            + 14.0
            + 30.0
            + 22.0
            + if code.is_empty() { 0.0 } else { 38.0 }
            + if bio.is_empty() { 0.0 } else { bio_h + 10.0 }
            + 14.0
            + 44.0
            + 20.0;
        k.card(f, x, y, w, h, false);
        let mid = x + w * 0.5;
        k.avatar(f, mid, y + 24.0 + 44.0, 44.0, &name);
        let mut cy = y + 24.0 + 88.0 + 14.0;
        let nw = k.width(f, &name, text::TITLE);
        k.strong(f, mid - nw * 0.5, cy, &name, k.l.text, text::TITLE);
        cy += 30.0;
        let handle = format!("@{}", username);
        let hw = k.width(f, &handle, text::BODY);
        f.draw_text(mid - hw * 0.5, cy, &handle, k.l.dim, text::BODY);
        cy += 22.0;
        if !code.is_empty() {
            let chip = format!("Friend code {}", code);
            let cw = k.width(f, &chip, text::CAPTION) + 24.0;
            f.fill_rect(mid - cw * 0.5, cy + 8.0, cw, 24.0, k.l.fill, radius::PILL);
            f.draw_text(mid - cw * 0.5 + 12.0, cy + 12.5, &chip, k.l.text, text::CAPTION);
            cy += 38.0;
        }
        if !bio.is_empty() {
            cy += 4.0;
            cy += k.para_at(f, x + 24.0, cy, &bio, text::BODY, k.l.dim, w - 48.0, true) + 6.0;
        }
        cy += 14.0;
        let bw = 200.0f32.min(w - 48.0);
        if k.button_at(f, "##editprofile", mid - bw * 0.5, cy, bw, 44.0, "Edit profile", Some(Icon::Pencil), Variant::Secondary, true) {
            self.open(Page::Edit);
        }
        f.reserve(w, h + space::L);
        if !self.profile.message.is_empty() && self.profile.loaded.is_none() {
            let m = self.profile.message.clone();
            k.note(f, Icon::Info, k.l.warning, &m);
        }
        let (requests, friends, unread) = if ready {
            (self.social.incoming().len(), self.social.friends.iter().filter(|x| !x.pending).count(), self.social.unread())
        } else {
            (0, 0, 0)
        };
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
        let rows = [fr, mr, nr, Row::new("Settings").icon(Icon::Gear, GREY).chevron()];
        match k.group(f, "##profilelinks", &rows) {
            Some(0) => self.open(Page::Friends),
            Some(1) => self.open(Page::Messages),
            Some(2) => self.open(Page::Notifications),
            Some(3) => self.open(Page::Settings),
            _ => {}
        }
        if k.group(f, "##signout", &[Row::new("Sign out").icon(Icon::SignOut, k.l.danger).tint(k.l.danger)]).is_some() {
            self.sign_out();
        }
    }

    fn edit_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if self.profile.loaded.is_none() {
            if let Some(a) = self.account.as_mut() {
                self.profile.load(a);
            }
        }
        if self.profile.loaded.is_none() {
            let m = format!("The profile could not be read: {}", self.profile.message);
            if k.empty(f, "##noprofile", Icon::Info, "Not available", &m, Some(("Try again", Icon::Refresh)), None) == Some(0) {
                self.profile.message.clear();
                self.profile.loaded = None;
            }
            return;
        }
        let name = self.profile.name.text();
        let (x, y) = f.cursor();
        k.avatar(f, x + k.col * 0.5, y + 44.0, 40.0, if name.is_empty() { "?" } else { &name });
        f.reserve(k.col, 100.0);
        k.label(f, "Display name");
        f.next_width(k.col);
        f.input("##name", "The name others see", &mut self.profile.name, false);
        f.reserve(k.col, space::M);
        k.label(f, "About me");
        f.next_width(k.col);
        f.input("##bio", "A line about you", &mut self.profile.bio, false);
        f.reserve(k.col, space::M);
        k.label(f, "Picture (an https address)");
        f.next_width(k.col);
        f.input("##avatar", "https://...", &mut self.profile.avatar, false);
        if !self.profile.avatar_ok() {
            f.reserve(k.col, space::XS);
            k.label(f, "The picture must be an https:// address.");
        }
        f.reserve(k.col, space::L);
        let changed = self.profile.changed();
        if k.button_ex(f, "##saveprofile", if changed { "Save" } else { "Nothing changed" }, Some(Icon::Check), Variant::Primary, changed) {
            if let Some(a) = self.account.as_mut() {
                self.profile.save(a);
            }
            self.haptic(1);
        }
        if !self.profile.message.is_empty() {
            let m = self.profile.message.clone();
            let ok = reads_ok(&m);
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.warning }, &m);
        }
    }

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

    fn friends_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.social_ready() {
            k.section(f, "Friends", None);
            k.skeleton_rows(f, 4);
            return;
        }
        if !self.social.message.is_empty() {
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
            // a friend's row opens your chat with them (a request you sent cannot be messaged yet)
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
            if let Some(i) = k.group(f, "##friends", &rows) {
                if !friends[i].pending {
                    let fr = friends[i].clone();
                    self.message_friend(&fr);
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

    fn notifications_page(&mut self, f: &mut Frame) {
        let k = self.k;
        if !self.social_ready() {
            k.skeleton_rows(f, 4);
            return;
        }
        let notes = self.social.notifications.clone();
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

    fn settings_page(&mut self, f: &mut Frame) {
        let k = self.k;
        k.section(f, "Account", None);
        if self.signed_in() {
            let who = self.account.as_ref().map(|a| a.username()).unwrap_or_default();
            let rows = [
                Row::new(format!("Signed in as {}", who)).avatar(self.display_name(), None),
                Row::new("Sign out").icon(Icon::SignOut, k.l.danger).tint(k.l.danger),
                Row::new("Delete account").icon(Icon::Trash, k.l.danger).tint(k.l.danger).chevron(),
            ];
            match k.group(f, "##account", &rows) {
                Some(1) => self.sign_out(),
                Some(2) => self.open_sheet(Sheet::Delete),
                _ => {}
            }
        } else if k.group(f, "##signinrow", &[Row::new("Sign in").icon(Icon::Person, k.l.accent).chevron()]).is_some() {
            self.open(Page::SignIn);
        }
        k.section(f, "This app", None);
        let pages = settings_rows(self.device);
        let rows: Vec<Row> = pages
            .iter()
            .map(|p| match p {
                Page::Device => {
                    Row::new(p.title()).icon(Icon::Device, k.l.info).sub("Editor versions on this computer, and Verify files").chevron()
                }
                _ => Row::new(p.title()).icon(Icon::Info, GREY).sub("The app, its data folder and the account server").chevron(),
            })
            .collect();
        if let Some(i) = k.group(f, "##appsettings", &rows) {
            self.open(pages[i]);
        }
    }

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
        k.group(f, "##aboutrows", &[Row::new("Account server").icon(Icon::Person, k.l.accent).value(server)]);
        k.section(f, "Data folder", None);
        let dir = self.launcher.data_dir().display().to_string();
        let per_line = ((k.col - 32.0) / 7.5) as usize;
        let path = break_path(&dir, per_line.max(20));
        let (x, y) = f.cursor();
        let ph = k.para_height(f, &path, text::BODY - 1.0, k.col - 32.0);
        k.card(f, x, y, k.col, ph + 28.0, false);
        k.para_at(f, x + 16.0, y + 14.0, &path, text::BODY - 1.0, k.l.dim, k.col - 32.0, false);
        f.reserve(k.col, ph + 28.0 + space::M);
    }

    // ---- sheets ---------------------------------------------------------------------------------------------------------

    /// A sheet's content (at the cursor, the sheet's column wide). True when it should close.
    pub(super) fn sheet_body(&mut self, f: &mut Frame, s: Sheet) -> bool {
        match s {
            Sheet::NewScene => self.new_scene_sheet(f),
            Sheet::AddObject => self.add_object_sheet(f),
            Sheet::Delete => self.delete_sheet(f),
            Sheet::Actions => self.actions_sheet(f),
            Sheet::Report => self.report_sheet(f),
        }
    }

    fn new_scene_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        k.para(
            f,
            "An empty scene opens in the Editor. Try ideas there; to keep them as a project, make one with the full editor on a computer.",
            text::BODY,
            k.l.dim,
            0.0,
        );
        f.reserve(k.col, space::M);
        if k.group(f, "##emptyscene", &[Row::new("Empty scene").icon(Icon::Plus, k.l.accent).sub("Opens in the Editor").chevron()])
            .is_some()
        {
            self.open_in_editor(None);
            return true;
        }
        k.button(f, "##cancelnew", "Cancel", None, Variant::Secondary)
    }

    fn add_object_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let icons = [Icon::Empty, Icon::Cube, Icon::Sphere, Icon::Camera, Icon::Sprite];
        let (x, y) = f.cursor();
        let cols = 3;
        let tw = split(k.col, cols);
        let th = 96.0;
        let mut chosen = None;
        for (i, ((kind, label), icon)) in ADD_KINDS.iter().zip(icons).enumerate() {
            let (cx, cy) = (x + (i % cols) as f32 * (tw + space::S), y + (i / cols) as f32 * (th + space::S));
            let hit = k.hit(f, &format!("##addkind{}", i), cx, cy, tw, th);
            k.card(f, cx, cy, tw, th, hit.held);
            k.tile(f, cx + (tw - 40.0) * 0.5, cy + 14.0, 40.0, icon, kind_color(icon, &k.l));
            let lw = k.width(f, label, text::BODY);
            k.strong(f, cx + (tw - lw) * 0.5, cy + 64.0, label, k.l.text, text::BODY);
            if hit.pressed {
                chosen = Some(*kind);
            }
        }
        let rows = ADD_KINDS.len().div_ceil(cols);
        f.reserve(k.col, rows as f32 * (th + space::S) + space::S);
        if let Some(kind) = chosen {
            self.editor.add(kind);
            self.editor_said();
            self.haptic(0);
            return true;
        }
        false
    }

    fn delete_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if let Some((ok, words)) = self.delete.result.clone() {
            k.note(f, if ok { Icon::Check } else { Icon::Info }, if ok { k.l.success } else { k.l.danger }, &words);
            if ok {
                self.signin.reset();
                self.social = Default::default();
                self.profile = Default::default();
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
