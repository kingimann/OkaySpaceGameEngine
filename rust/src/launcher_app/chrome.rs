//! The app's frame around the pages: on a phone the large title under the safe area (with Back inside Profile and an action at
//! the right), the page, and the tab bar with icons above the home bar; on a PC a sidebar. And what moves: pages slide in when
//! pushed and fade between tabs, a swipe from the left edge (or Escape, or a phone's back button) goes back, a pull at the top refreshes, sheets rise from the bottom
//! over a dimmed page (a centred card on a PC), and toasts say what happened. Drawn with [`super::kit`] and [`super::style`].

use super::kit::Kit;
use super::nav::{badge_text, swipe_goes_back, Page, Section, SECTIONS};
use super::style::{ease_out, motion, progress, radius, space, text};
use super::{App, MARGIN};
use crate::{Frame, Icon, Rgba};

/// How a page comes in.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Motion {
    /// Opened from the page before it: slides in from the right.
    Push,
    /// Back: comes in from a little to the left.
    Pop,
    /// Another section: fades in.
    Tab,
}

/// What a sheet over the page holds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sheet {
    SignIn,
    NewScene,
    AddObject,
    /// Profile > Settings > Delete account (the nav's Delete page, drawn as a sheet over Settings).
    Delete,
    /// What can be done with a message, a post, a server or a person (report, block, join).
    Actions,
    /// Report something: the reasons to pick from.
    Report,
}

/// A short message near the bottom.
#[derive(Clone, Debug, PartialEq)]
pub struct Toast {
    pub text: String,
    pub kind: ToastKind,
    pub t0: f64,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ToastKind {
    Done,
    Info,
    Problem,
}

impl ToastKind {
    /// From the words of a message: failures read as problems, "Saved", "Sent" and the like as done.
    pub fn of(s: &str) -> ToastKind {
        let l = s.to_ascii_lowercase();
        let bad = ["can't", "cannot", "could not", "couldn't", "failed", "not ", "error", "wrong", "no "];
        let good = [
            "saved",
            "sent",
            "added",
            "deleted",
            "signed in",
            "signed out",
            "accepted",
            "declined",
            "done",
            "up to date",
            "undone",
            "redone",
            "started",
            "blocked",
            "posted",
            "replied",
            "group made",
            "report sent",
        ];
        if bad.iter().any(|w| l.starts_with(w) || l.contains(&format!(" {}", w.trim()))) && !good.iter().any(|w| l.starts_with(w)) {
            ToastKind::Problem
        } else if good.iter().any(|w| l.contains(w)) {
            ToastKind::Done
        } else {
            ToastKind::Info
        }
    }
}

/// The page's x offset and how much of the page colour lies over it (0..1) for a motion `p` (0..1) of the way through, on a
/// page `w` wide.
pub fn motion_frame(m: Motion, p: f32, w: f32) -> (f32, f32) {
    let e = ease_out(p);
    match m {
        Motion::Push => (w * (1.0 - e), 0.0),
        Motion::Pop => (-w * 0.25 * (1.0 - e), 0.5 * (1.0 - e)),
        Motion::Tab => (0.0, 1.0 - e),
    }
}

/// How far a pull at the top must go to refresh (points).
pub const PULL_TO_REFRESH: f32 = 72.0;
/// How far from the left edge a back swipe starts, and how far it must go.
pub const EDGE: f32 = 24.0;
pub const SWIPE_BACK: f32 = 90.0;

impl App {
    pub(super) fn show_toast(&mut self, s: &str) {
        let kind = ToastKind::of(s);
        self.toast = Some(Toast { text: s.to_string(), kind, t0: self.now });
        if kind == ToastKind::Done {
            self.haptic(1);
        }
    }

    /// A short buzz on a phone (nothing on a PC or in the browser).
    pub(super) fn haptic(&mut self, kind: i32) {
        if self.device == super::nav::Device::Phone {
            self.pending_haptic = Some(kind);
        }
    }

    pub(super) fn open_sheet(&mut self, s: Sheet) {
        if s == Sheet::Delete {
            self.open(Page::Delete);
            return;
        }
        self.sheet = Some(s);
        self.sheet_t0 = self.now;
        self.sheet_closing = None;
        self.haptic(0);
    }
    pub(super) fn close_sheet(&mut self) {
        if self.active_sheet().is_some() && self.sheet_closing.is_none() {
            self.sheet_closing = Some(self.now);
        }
    }
    /// The sheet shown: the one opened, or Delete account while that page is on top.
    pub(super) fn active_sheet(&self) -> Option<Sheet> {
        if self.nav.page() == Page::Delete {
            Some(Sheet::Delete)
        } else {
            self.sheet
        }
    }
    fn finish_closing(&mut self) {
        if self.active_sheet() == Some(Sheet::Delete) {
            self.nav.back();
        }
        self.sheet = None;
        self.sheet_closing = None;
    }

    /// The signed-in person's name as others see it (the display name once the profile is read, else the username): the
    /// avatar's initials and colour are worked out from it everywhere.
    pub(super) fn display_name(&self) -> String {
        match &self.profile.loaded {
            Some(p) if !p.display_name.is_empty() => p.display_name.clone(),
            _ => self.account.as_ref().map(|a| a.username()).unwrap_or_default(),
        }
    }

    /// Back one page (the button, the swipe): the page under it comes in from the left.
    pub(super) fn back(&mut self) {
        if self.nav.back() {
            self.motion = Some((Motion::Pop, self.now));
        }
    }

    /// One frame of the whole app.
    pub(super) fn draw(&mut self, f: &mut Frame) {
        let (w, h) = (f.width, f.height);
        self.phone = w < 700.0 || h > w;
        self.now = match self.frame_time {
            Some(dt) => self.frames as f64 * dt,
            None => f.time(),
        };
        if let Some(k) = self.pending_haptic.take() {
            f.haptic(k);
        }
        if !self.status.is_empty() {
            let s = std::mem::take(&mut self.status);
            self.show_toast(&s);
        }
        if let Some(t) = self.sheet_closing {
            if progress(self.now, t, motion::SHEET * 0.8) >= 1.0 {
                self.finish_closing();
            }
        }
        self.safe = f.safe_area();
        let mut k = Kit::new(f, self.phone, self.now);
        k.blocked = self.active_sheet().is_some();
        self.k = k;
        if f.back_pressed() {
            self.back_key();
        }
        self.gestures(f, w);
        let current = self.nav.section_index();
        let mut go_to = None;
        let (mut dx, fade) = match self.motion {
            Some((m, t0)) => {
                let len = if m == Motion::Tab { motion::TAB } else { motion::PUSH };
                let p = progress(self.now, t0, len);
                if p >= 1.0 {
                    self.motion = None;
                }
                motion_frame(m, p, w)
            }
            None => (0.0, 0.0),
        };
        dx += self.swipe_dx;
        if self.phone {
            let [_, st, _, sb] = self.safe;
            let tabs_h = 58.0 + sb.max(8.0);
            let page_h = h - tabs_h;
            let top = if st > 0.0 { st } else { 12.0 };
            f.panel("##page", dx, 0.0, w, page_h, false, |f| {
                let col = w - 2.0 * MARGIN;
                self.k.col = col;
                if self.editor_takes_page() {
                    // the touch editor fills the page (editor/screen.rs)
                    self.editor_screen(f, dx, 0.0, w, page_h, top);
                    return;
                }
                let head = self.header(f, dx + MARGIN, top, col);
                // the scrolling column (its own inner margin taken back, 8 points on the right for the slim scroll bar)
                let pad = self.child_pad;
                f.set_cursor(dx + MARGIN - pad, top + head);
                self.child_at = dx + MARGIN - pad;
                f.scroll("##body", col + 8.0 + 2.0 * pad, 0.0, |f| self.body_with_pull(f));
            });
            if dx > 0.5 {
                // the edge of a page sliding in: a soft shadow on what lies under it
                f.layer("##edge", 0.0, 0.0, dx, page_h, self.k.l.scrim.alpha(0.5 * (dx / w).min(1.0)), |_| {});
            }
            f.panel("##tabs", 0.0, page_h, w, tabs_h, true, |f| {
                go_to = self.tab_bar(f, 0.0, page_h, w, tabs_h, current);
            });
            if fade > 0.01 {
                f.layer("##fade", 0.0, 0.0, w, page_h, self.k.l.page.alpha(fade), |_| {});
            }
        } else {
            let side = 248.0f32;
            f.panel("##side", 0.0, 0.0, side, h, true, |f| {
                go_to = self.sidebar(f, side, h, current);
            });
            let col = (w - side - 2.0 * 32.0).min(760.0);
            f.panel("##page", side + dx, 0.0, w - side, h, false, |f| {
                self.k.col = col;
                if self.editor_takes_page() {
                    self.editor_screen(f, side + dx, 0.0, w - side, h, 8.0);
                    return;
                }
                let x = side + dx + 32.0;
                let head = self.header(f, x, 24.0, col);
                let pad = self.child_pad;
                f.set_cursor(x - pad, 24.0 + head);
                self.child_at = x - pad;
                f.scroll("##body", col + 8.0 + 2.0 * pad, 0.0, |f| self.body_with_pull(f));
            });
            if fade > 0.01 {
                f.layer("##fade", side, 0.0, w - side, h, self.k.l.page.alpha(fade), |_| {});
            }
        }
        self.draw_sheet(f, w, h);
        self.draw_toast(f, w, h);
        if let Some(i) = go_to {
            self.haptic(0);
            self.tap(SECTIONS[i].0);
        }
    }

    /// The back swipe from the left edge (a phone, a page that has Back).
    fn gestures(&mut self, f: &mut Frame, w: f32) {
        let (px, _py, down) = f.pointer();
        self.prev_down = self.was_down;
        let pressed_now = down && !self.was_down;
        if self.phone && self.nav.can_go_back() && self.active_sheet().is_none() && pressed_now && px < EDGE {
            self.swipe = Some((px, self.now));
        }
        if let Some((sx, t0)) = self.swipe {
            if down {
                self.swipe_dx = (px - sx).clamp(0.0, w);
            } else {
                // far enough, or a quick flick
                if swipe_goes_back(self.swipe_dx, self.now - t0, SWIPE_BACK) {
                    self.back();
                    self.haptic(0);
                }
                self.swipe = None;
                self.swipe_dx = 0.0;
            }
        }
        self.was_down = down;
    }

    /// The page's body with pull to refresh at its top (Home, Games, Projects and Profile's own page).
    fn body_with_pull(&mut self, f: &mut Frame) {
        if self.pending_top {
            f.set_scroll_y(0.0);
            self.pending_top = false;
        }
        let can_pull = match self.nav.page() {
            Page::Main => self.nav.section != Section::Editor && (self.nav.section != Section::Profile || self.signed_in()),
            Page::Friends
            | Page::Notifications
            | Page::Messages
            | Page::Servers
            | Page::Forums
            | Page::ForumSection
            | Page::ForumThread => true,
            _ => false,
        };
        let (cx, cy) = f.cursor();
        self.child_pad = (cx - self.child_at).clamp(0.0, 40.0); // the scrolling area's own inner margin, taken back next frame
        if can_pull && !self.k.blocked {
            let (px, py, down) = f.pointer();
            let inside = px >= cx && px <= cx + self.k.col && py >= cy;
            if down && !self.prev_down && inside && f.scroll_y() <= 0.5 && self.swipe.is_none() {
                self.pull = Some(py);
            }
            if let Some(start) = self.pull {
                if down {
                    self.pull_d = (py - start).max(0.0);
                } else {
                    if self.pull_d >= PULL_TO_REFRESH {
                        self.refresh_all();
                    }
                    self.pull = None;
                    self.pull_d = 0.0;
                }
            }
        }
        if self.pull_d > 4.0 {
            // the content moves down with the finger (at half its speed), and a refresh mark shows in the gap
            let gap = (self.pull_d * 0.5).min(70.0);
            let ready = self.pull_d >= PULL_TO_REFRESH;
            let c = if ready { self.k.l.accent } else { self.k.l.faint };
            let mid = cx + self.k.col * 0.5;
            f.fill_circle(mid, cy + gap * 0.5, 16.0, self.k.l.card);
            f.icon(Icon::Refresh, mid, cy + gap * 0.5, 18.0, c);
            f.reserve(self.k.col, gap);
        }
        self.body(f);
    }

    /// A pull at the top: the launcher's lists and the account's are read again.
    pub(super) fn refresh_all(&mut self) {
        let _ = self.launcher.refresh();
        self.social.fresh = false;
        self.chats.fresh = false;
        self.chats.open_fresh = false;
        self.forums.fresh = false;
        self.forums.posts_fresh = false;
        self.servers.fresh = false;
        self.profile.loaded = None;
        self.profile.message.clear();
        self.haptic(0);
        self.toast = Some(Toast { text: "Up to date".into(), kind: ToastKind::Done, t0: self.now });
    }

    /// The page's heading: Back (inside Profile), the large title, an action at the right. Returns its height.
    fn header(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) -> f32 {
        let k = self.k;
        let mut h = 0.0;
        if self.nav.can_go_back() && self.nav.page() != Page::Delete {
            let parent_owned = self.nav.parent().map(|p| self.page_title(p)).unwrap_or_default();
            let parent = parent_owned.as_str();
            let tw = k.width(f, parent, text::HEADLINE);
            let hit = k.hit(f, "##back", x - 8.0, y, tw + 40.0, 44.0);
            let c = if hit.held { k.l.accent_pressed } else { k.l.accent };
            f.icon(Icon::ChevronLeft, x + 4.0, y + 22.0, 20.0, c);
            f.draw_text(x + 20.0, y + 12.5, parent, c, text::HEADLINE);
            if hit.pressed {
                self.back();
            }
            h += 40.0;
        }
        let size = if self.phone { text::LARGE_TITLE } else { 28.0 };
        let shown = if self.nav.page() == Page::Delete { self.nav.parent().unwrap_or(Page::Main) } else { self.nav.page() };
        // a name (a person's, a section's) can be long: cut to the room left beside the action at the right
        let title = super::style::fit(&self.page_title(shown), w - 64.0, |t| f.measure(t, size).0);
        k.strong(f, x, y + h + 6.0, &title, k.l.text, size);
        // the action at the right, centred on the title
        let cy = y + h + 6.0 + size * 0.62;
        let right = x + w - 20.0;
        match self.nav.section {
            Section::Home if self.signed_in() && self.nav.page() == Page::Main => {
                let name = self.display_name();
                let unread = if self.social.fresh { self.social.unread() } else { 0 };
                if k.icon_button(f, "##chats", right - 96.0, cy, 44.0, Icon::Chat, k.l.text, None, true) {
                    self.open(Page::Messages);
                }
                if let Some(b) = badge_text(self.chats.unread.max(0) as usize) {
                    self.badge(f, right - 84.0, cy - 12.0, &b);
                }
                if k.icon_button(f, "##bell", right - 48.0, cy, 44.0, Icon::Bell, k.l.text, None, true) {
                    self.open(Page::Notifications);
                }
                if unread > 0 {
                    f.fill_circle(right - 38.0, cy - 10.0, 5.0, k.l.danger);
                }
                let hit = k.hit(f, "##me", right - 18.0, cy - 18.0, 36.0, 36.0);
                k.avatar(f, right, cy, if hit.held { 16.0 } else { 17.0 }, &name);
                if hit.pressed {
                    self.go(Section::Profile);
                }
            }
            Section::Profile
                if self.nav.page() == Page::Main && k.icon_button(f, "##gear", right, cy, 44.0, Icon::Gear, k.l.text, None, true) =>
            {
                self.open(Page::Settings);
            }
            _ => self.page_action(f, right, cy),
        }
        h + 6.0 + size * 1.25 + space::S
    }

    /// How many new things Profile has (unread notifications and friend requests), once they have been read.
    fn new_count(&self) -> usize {
        let chats = if self.signed_in() { self.chats.unread.max(0) as usize } else { 0 };
        if self.social.fresh {
            self.social.unread() + self.social.incoming().len() + chats
        } else {
            chats
        }
    }

    /// A small red count (`text`) centred at (cx, cy).
    pub(super) fn badge(&self, f: &mut Frame, cx: f32, cy: f32, text: &str) {
        let k = self.k;
        let size = 11.0;
        let tw = k.width(f, text, size);
        let bw = (tw + 10.0).max(18.0);
        f.fill_rect(cx - bw * 0.5 - 1.5, cy - 10.5, bw + 3.0, 21.0, k.l.elevated, radius::PILL); // a ring so it stands off the icon
        f.fill_rect(cx - bw * 0.5, cy - 9.0, bw, 18.0, k.l.danger, radius::PILL);
        k.strong(f, cx - tw * 0.5, cy - size * 0.62, text, Rgba::rgb(255, 255, 255), size);
    }

    /// The tab bar: an icon over each section's name across the whole bar (each tab is its full width and 58 points tall to
    /// tap); the chosen one in the accent with a soft pill behind its icon; a count on Profile when something is new.
    fn tab_bar(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, current: usize) -> Option<usize> {
        let k = self.k;
        f.fill_rect(x, y, w, h, k.l.elevated, 0.0);
        f.line(x, y, x + w, y, k.l.line, 1.0);
        let tw = w / SECTIONS.len() as f32;
        let badge = badge_text(self.new_count());
        let mut r = None;
        for (i, (sec, name)) in SECTIONS.iter().enumerate() {
            let tx = x + tw * i as f32;
            let hit = k.hit(f, &format!("##tab{}", i), tx, y, tw, 58.0);
            let on = i == current;
            let c = if on { k.l.accent } else { k.l.dim };
            let mid = tx + tw * 0.5;
            let icon_y = y + 20.0 + if hit.held { 1.0 } else { 0.0 };
            let pill = (tw - 8.0).min(56.0);
            if on || hit.held {
                f.fill_rect(mid - pill * 0.5, icon_y - 14.0, pill, 28.0, if on { k.l.tonal } else { k.l.fill }, radius::PILL);
            }
            f.icon(section_icon(*sec), mid, icon_y, 22.0, c);
            let lw = k.width(f, name, 11.0);
            if on {
                k.strong(f, mid - lw * 0.5, y + 38.0, name, c, 11.0);
            } else {
                f.draw_text(mid - lw * 0.5, y + 38.0, name, c, 11.0);
            }
            if *sec == Section::Profile {
                if let Some(b) = badge.as_deref() {
                    self.badge(f, mid + 14.0, y + 9.0, b);
                }
            }
            if hit.pressed {
                r = Some(i);
            }
        }
        r
    }

    /// The PC's sidebar: the mark and the name, the sections with icons, and who is signed in at the bottom.
    fn sidebar(&mut self, f: &mut Frame, w: f32, h: f32, current: usize) -> Option<usize> {
        let k = self.k;
        f.fill_rect(0.0, 0.0, w, h, k.l.card, 0.0);
        f.line(w - 0.5, 0.0, w - 0.5, h, k.l.line, 1.0);
        f.mark(36.0, 44.0, 36.0);
        k.strong(f, 64.0, 30.0, "OkaySpace", k.l.text, 19.0);
        let sub = if self.device == super::nav::Device::Web { "Test version" } else { "Your games and projects" };
        f.draw_text(64.0, 53.0, sub, k.l.dim, text::CAPTION);
        let mut r = None;
        for (i, (sec, name)) in SECTIONS.iter().enumerate() {
            let y = 92.0 + i as f32 * 48.0;
            let hit = k.hit(f, &format!("##side{}", i), 12.0, y, w - 24.0, 44.0);
            let on = i == current;
            if on || hit.held {
                f.fill_rect(12.0, y, w - 24.0, 44.0, if on { k.l.tonal } else { k.l.fill }, radius::MEDIUM);
            }
            let c = if on { k.l.accent } else { k.l.text };
            f.icon(section_icon(*sec), 38.0, y + 22.0, 22.0, if on { k.l.accent } else { k.l.dim });
            k.strong(f, 60.0, y + 12.0, name, c, text::BODY);
            if *sec == Section::Profile {
                if let Some(b) = badge_text(self.new_count()) {
                    self.badge(f, w - 40.0, y + 22.0, &b);
                }
            }
            if hit.pressed {
                r = Some(i);
            }
        }
        // who is signed in
        let y = h - 72.0;
        f.line(16.0, y, w - 16.0, y, k.l.line, 1.0);
        let hit = k.hit(f, "##sidewho", 12.0, y + 8.0, w - 24.0, 56.0);
        if hit.held {
            f.fill_rect(12.0, y + 8.0, w - 24.0, 56.0, k.l.fill, radius::MEDIUM);
        }
        match self.account.as_ref().filter(|a| a.signed_in()).map(|a| a.username()) {
            Some(u) => {
                k.avatar(f, 40.0, y + 36.0, 18.0, &self.display_name());
                k.strong(f, 68.0, y + 20.0, &u, k.l.text, text::BODY);
                f.draw_text(68.0, y + 40.0, "Signed in", k.l.dim, text::CAPTION);
                if hit.pressed {
                    r = Some(4);
                }
            }
            None => {
                f.fill_circle(40.0, y + 36.0, 18.0, k.l.fill);
                f.icon(Icon::Person, 40.0, y + 36.0, 20.0, k.l.dim);
                k.strong(f, 68.0, y + 27.0, "Sign in", k.l.accent, text::BODY);
                if hit.pressed {
                    self.open_sheet(Sheet::SignIn);
                }
            }
        }
        r
    }

    /// The sheet over the page: the dim behind it (a tap there closes it), the sheet rising from the bottom (a centred card
    /// on a PC) with its grabber, title and close button, then its content.
    fn draw_sheet(&mut self, f: &mut Frame, w: f32, h: f32) {
        let Some(sheet) = self.active_sheet() else { return };
        let p_in = ease_out(progress(self.now, self.sheet_t0, motion::SHEET));
        let p = match self.sheet_closing {
            Some(t) => p_in * (1.0 - ease_out(progress(self.now, t, motion::SHEET * 0.8))),
            None => p_in,
        };
        let l = self.k.l;
        let [_, st, _, sb] = self.safe;
        let (sw, sx) = if self.phone { (w, 0.0) } else { (480.0f32.min(w - 48.0), (w - 480.0f32.min(w - 48.0)) * 0.5) };
        let pad = if self.phone { 20.0 } else { 28.0 };
        let head = 64.0;
        let content = self.sheet_h;
        let full = (head + content + pad + if self.phone { sb } else { 0.0 }).min(h - st - 24.0);
        let (sy, slide) = if self.phone { (h - full * p, 0.0) } else { ((h - full) * 0.45, 24.0 * (1.0 - p)) };
        let mut close = false;
        f.layer("##scrim", 0.0, 0.0, w, h, l.scrim.alpha(p), |f| {
            // a tap on the dim (not on the sheet) closes it
            let (px, py, _) = f.pointer();
            let on_sheet = px >= sx && px <= sx + sw && py >= sy + slide && py <= sy + slide + full;
            if f.hit("##scrimhit", 0.0, 0.0, w, h).pressed && !on_sheet {
                close = true;
            }
        });
        let mut k = self.k.with_col(sw - 2.0 * pad);
        k.blocked = false;
        self.k = k;
        f.layer("##sheet", sx, sy + slide, sw, full + 40.0, Rgba(0), |f| {
            let y = sy + slide;
            let r = if self.phone { 22.0 } else { radius::LARGE };
            f.fill_rect(sx, y, sw, full + if self.phone { 40.0 } else { 0.0 }, l.elevated, r);
            if !self.phone {
                f.stroke_rect(sx, y, sw, full, l.line, r, 1.0);
            }
            if self.phone {
                f.fill_rect(sx + sw * 0.5 - 18.0, y + 7.0, 36.0, 5.0, l.faint.alpha(0.6), radius::PILL);
            }
            let title = sheet_title(sheet);
            k.strong(f, sx + pad, y + 24.0, title, l.text, 20.0);
            if k.icon_button(f, "##close", sx + sw - pad - 10.0, y + 36.0, 36.0, Icon::Close, l.dim, Some(l.fill), true) {
                close = true;
            }
            let cp = self.child_pad;
            f.set_cursor(sx + pad - cp, y + head);
            f.scroll("##sheetbody", k.col + 8.0 + 2.0 * cp, (full - head - pad * 0.5).max(60.0), |f| {
                let (_, top) = f.cursor();
                if self.sheet_body(f, sheet) {
                    close = true;
                }
                let (_, end) = f.cursor();
                self.sheet_h = (end - top).max(80.0);
            });
        });
        if close {
            self.close_sheet();
        }
    }

    /// A toast near the bottom: it slides up, stays, then fades.
    fn draw_toast(&mut self, f: &mut Frame, w: f32, h: f32) {
        let Some(t) = self.toast.clone() else { return };
        let age = self.now - t.t0;
        if age > motion::TOAST {
            self.toast = None;
            return;
        }
        let k = self.k;
        let l = k.l;
        let tw = (w - 32.0).min(420.0);
        let inner = tw - 56.0 - 16.0;
        let th = (k.para_height(f, &t.text, text::BODY, inner) + 24.0).max(48.0);
        let appear = ease_out(progress(self.now, t.t0, 0.22));
        let leave = 1.0 - progress(self.now, t.t0 + motion::TOAST - 0.3, 0.3);
        let a = appear.min(leave);
        let bottom = if self.phone { h - 58.0 - self.safe[3].max(8.0) - 12.0 } else { h - 24.0 };
        let x = if self.phone { (w - tw) * 0.5 } else { 248.0 + (w - 248.0 - tw) * 0.5 };
        let y = bottom - th + 16.0 * (1.0 - appear);
        let (icon, c) = match t.kind {
            ToastKind::Done => (Icon::Check, l.success),
            ToastKind::Info => (Icon::Info, l.info),
            ToastKind::Problem => (Icon::Close, l.danger),
        };
        let bg = Rgba::rgb(44, 44, 50).mix(l.elevated, 0.35);
        f.layer("##toast", x, y, tw, th, Rgba(0), |f| {
            f.fill_rect(x, y, tw, th, bg.alpha(a), radius::MEDIUM + 2.0);
            f.fill_circle(x + 26.0, y + th * 0.5, 14.0, c.alpha(0.22 * a));
            f.icon(icon, x + 26.0, y + th * 0.5, 16.0, c.alpha(a));
            let ph = k.para_height(f, &t.text, text::BODY, inner);
            k.para_at(f, x + 52.0, y + (th - ph) * 0.5, &t.text, text::BODY, Rgba::rgb(240, 240, 244).alpha(a), inner, false);
            if f.hit("##toasthit", x, y, tw, th).pressed {
                self.toast = None;
            }
        });
    }
}

/// Each section's icon in the tab bar and the sidebar.
pub fn section_icon(s: Section) -> Icon {
    match s {
        Section::Home => Icon::Home,
        Section::Games => Icon::Gamepad,
        Section::Projects => Icon::Folder,
        Section::Editor => Icon::Pencil,
        Section::Profile => Icon::Person,
    }
}

pub fn sheet_title(s: Sheet) -> &'static str {
    match s {
        Sheet::SignIn => "Sign in",
        Sheet::NewScene => "New project",
        Sheet::AddObject => "Add an object",
        Sheet::Delete => "Delete account",
        Sheet::Actions => "Options",
        Sheet::Report => "Report",
    }
}

/// The width of each of `n` buttons side by side across `col` with 8-point gaps.
pub fn split(col: f32, n: usize) -> f32 {
    let n = n.max(1) as f32;
    ((col - (n - 1.0) * space::S) / n).floor()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn motions() {
        assert_eq!(motion_frame(Motion::Push, 0.0, 390.0), (390.0, 0.0));
        assert_eq!(motion_frame(Motion::Push, 1.0, 390.0), (0.0, 0.0));
        let (x, fade) = motion_frame(Motion::Pop, 0.0, 400.0);
        assert_eq!((x, fade), (-100.0, 0.5));
        assert_eq!(motion_frame(Motion::Tab, 0.0, 400.0), (0.0, 1.0));
        assert_eq!(motion_frame(Motion::Tab, 1.0, 400.0), (0.0, 0.0));
        // a push is more than half way in by half its time (it eases out)
        assert!(motion_frame(Motion::Push, 0.5, 400.0).0 < 100.0);
    }

    #[test]
    fn toast_kinds() {
        assert_eq!(ToastKind::of("Saved."), ToastKind::Done);
        assert_eq!(ToastKind::of("Request sent to sam"), ToastKind::Done);
        assert_eq!(ToastKind::of("Can't play Kart: the file is missing"), ToastKind::Problem);
        assert_eq!(ToastKind::of("Could not open it: no scene"), ToastKind::Problem);
        assert_eq!(ToastKind::of("Starting Kart Rally"), ToastKind::Info);
        assert_eq!(ToastKind::of("Blocked sam. They can't message you, and you won't see their messages."), ToastKind::Done);
        assert_eq!(ToastKind::of("Report sent. Thanks, a moderator will look at it."), ToastKind::Done);
        assert_eq!(ToastKind::of("Couldn't reach the server. Your report was not sent."), ToastKind::Problem);
    }

    #[test]
    fn splitting() {
        assert_eq!(split(358.0, 2), 175.0);
        assert_eq!(split(358.0, 1), 358.0);
    }
}
