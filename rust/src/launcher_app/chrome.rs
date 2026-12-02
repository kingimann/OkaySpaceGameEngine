//! The app's frame around the pages: on a phone the large title under the safe area (with Back inside Profile and an action at
//! the right), the page, and the tab bar with icons above the home bar; on a PC a sidebar. And what moves: pages slide in when
//! pushed and fade between tabs, a swipe from the left edge (or Escape, or a phone's back button) goes back, a pull at the top refreshes, sheets rise from the bottom
//! over a dimmed page (a centred card on a PC), and toasts say what happened. Drawn with [`super::kit`] and [`super::style`].

#[cfg(test)]
use super::community::COMPOSER_H;
use super::gesture::{drawer_width, pointer_pull};
use super::kit::Kit;
use super::nav::{badge_text, swipe_goes_back, Dest, Page, Section, DESTINATIONS, SECTIONS};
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
    NewScene,
    AddObject,
    /// The touch editor's More: the selected object's actions (also a long press on it) and the scene's less common jobs.
    EditorMore,
    /// The touch editor's picker list: a Part property's values.
    EditorChoice,
    /// Profile > Settings > Delete account (the nav's Delete page, drawn as a sheet over Settings).
    Delete,
    /// What can be done with a message, a post, a server or a person (report, block, join).
    Actions,
    /// Report something: the reasons to pick from.
    Report,
    /// The cloud: a project's backup, a conflict, Share to test, Enter a code, a shared game (cloud.rs, share.rs).
    Cloud(super::cloud::CloudSheet),
    /// A message held down: react, reply, copy, edit, delete, report, block.
    Message,
    /// A conversation's options: search, pin, mute, mark unread, people, rename, leave.
    ChatOptions,
    /// A group's people: add friends, take someone out (the group's owner).
    Members,
    /// Rename a group.
    Rename,
    /// Messages > +: a new message to a friend, or a new group.
    NewChat,
    /// Send a photo or a file.
    Attach,
    /// Forward messages: pick the conversation.
    Forward,
    /// A message's details: when it was sent, and who has read it.
    MessageInfo,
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

/// How far from the left edge a back swipe starts, and how far it must go.
pub const EDGE: f32 = 24.0;
pub const SWIPE_BACK: f32 = 90.0;
/// The header row's height, the tab bar's (above the home bar), and the PC sidebar's width (points).
pub const HEADER_H: f32 = 52.0;
pub const TAB_BAR: f32 = 50.0;
pub const SIDEBAR_W: f32 = 248.0;

/// Where a phone's parts go on a screen `h` tall with the notch's `top` and the home bar's `bottom` insets, the keyboard
/// covering `keyboard` points, in a conversation (`chat`: its message box is pinned at the bottom and the tab bar hides) or not.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct PhoneLayout {
    /// Where the header starts.
    pub top: f32,
    /// The page's height (down to the tab bar, or the whole screen when it hides).
    pub page_h: f32,
    /// Where the scrolling content ends (above the tab bar, the pinned message box or the keyboard).
    pub body_bottom: f32,
    /// The tab bar's height (0: hidden).
    pub tabs_h: f32,
}

/// The phone's layout with the box pinned under a conversation `composer` points high (0: not a conversation; taller than
/// `community::COMPOSER_H` while a quote of the message it answers sits over it).
pub fn phone_layout(h: f32, top: f32, bottom: f32, keyboard: f32, composer: f32) -> PhoneLayout {
    let chat = composer > 0.0; // in a conversation: its message box is pinned at the bottom and the tab bar hides
    let top = if top > 0.0 { top } else { 12.0 };
    // the tab bar hides in a conversation and while the keyboard is up (the keyboard would cover it)
    let tabs_h = if chat || keyboard > 0.0 { 0.0 } else { TAB_BAR + bottom.max(6.0) };
    let page_h = h - tabs_h;
    let footer = composer;
    let under = if keyboard > 0.0 {
        keyboard
    } else if tabs_h > 0.0 {
        0.0
    } else {
        bottom
    };
    PhoneLayout { top, page_h, body_bottom: page_h - under - footer, tabs_h }
}

/// The pull's spinner: 8 marks round (cx, cy), as many shown as the pull has reached (0..1); while `turning` they all show and
/// a brighter one goes round.
#[allow(clippy::too_many_arguments)]
pub fn spinner(f: &mut Frame, cx: f32, cy: f32, r: f32, reach: f32, turning: bool, now: f64, l: &super::style::Look) {
    f.fill_circle(cx, cy, r + 9.0, l.card);
    f.stroke_circle(cx, cy, r + 9.0, l.line, 1.0);
    let n = 8;
    let shown = (reach * n as f32).ceil() as usize;
    let head = ((now * 10.0) as usize) % n;
    for i in 0..n.min(shown.max(if turning { n } else { 0 })) {
        let a = -std::f32::consts::FRAC_PI_2 + i as f32 * std::f32::consts::TAU / n as f32;
        let (dx, dy) = (a.cos(), a.sin());
        let age = (head + n - i) % n;
        let alpha = if turning { 1.0 - age as f32 / n as f32 * 0.8 } else { 0.85 };
        let c = l.accent.alpha(alpha);
        f.line(cx + dx * r * 0.45, cy + dy * r * 0.45, cx + dx * r, cy + dy * r, c, 2.5);
    }
}

/// Each place's icon in the side menu and the sidebar.
pub fn dest_icon(d: Dest) -> Icon {
    match d {
        Dest::Section(s) => section_icon(s),
        Dest::Page(Page::Friends) => Icon::Friends,
        Dest::Page(Page::Forums) => Icon::Forum,
        Dest::Page(Page::Servers) => Icon::Server,
        Dest::Page(Page::Notifications) => Icon::Bell,
        Dest::Page(Page::Settings) => Icon::Gear,
        Dest::Page(Page::Achievements) => Icon::Sparkle,
        Dest::Page(_) => Icon::Info,
    }
}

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
        self.keyboard = f.keyboard_inset();
        f.set_phone_scroll_bars(self.phone);
        let mut k = Kit::new(f, self.phone, self.now);
        let drawer_shown = self.phone && self.drawer.shown(self.now);
        k.blocked = self.active_sheet().is_some() || drawer_shown;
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
        let chat = self.nav.page() == Page::Chat;
        if self.phone {
            let [_, st, _, sb] = self.safe;
            let kb = self.keyboard;
            let lay = phone_layout(h, st, sb, kb, if chat { self.composer_height() } else { 0.0 });
            f.panel("##page", dx, 0.0, w, lay.page_h, false, |f| {
                f.fill_rect(dx, 0.0, w, lay.page_h, self.k.l.page, 0.0);
                let col = w - 2.0 * MARGIN;
                self.k.col = col;
                if self.editor_takes_page() {
                    // the touch editor fills the page (editor/screen.rs), ending on the keyboard while one is up so the box
                    // being typed in (Object Settings) stays above it
                    self.editor_screen(f, dx, 0.0, w, lay.body_bottom, lay.top);
                    return;
                }
                let head = self.header(f, dx + MARGIN, lay.top, col);
                // the scrolling column (its own inner margin taken back, 8 points on the right for the slim scroll bar), ending
                // above the keyboard, the box pinned under a conversation, or the tab bar
                let pad = self.child_pad;
                let body_top = lay.top + head;
                f.set_cursor(dx + MARGIN - pad, body_top);
                self.child_at = dx + MARGIN - pad;
                f.scroll("##body", col + 8.0 + 2.0 * pad, (lay.body_bottom - body_top).max(80.0), |f| self.body_with_pull(f));
                if self.scrolled {
                    f.line(dx, body_top - 1.0, dx + w, body_top - 1.0, self.k.l.line, 1.0);
                }
                if chat {
                    f.fill_rect(dx, lay.body_bottom, w, lay.page_h - lay.body_bottom, self.k.l.elevated, 0.0);
                    f.line(dx, lay.body_bottom, dx + w, lay.body_bottom, self.k.l.line, 1.0);
                    self.chat_composer(f, dx + MARGIN, lay.body_bottom, col);
                }
            });
            if dx > 0.5 {
                // the edge of a page sliding in: a soft shadow on what lies under it
                f.layer("##edge", 0.0, 0.0, dx, lay.page_h, self.k.l.scrim.alpha(0.5 * (dx / w).min(1.0)), |_| {});
            }
            if lay.tabs_h > 0.0 {
                f.panel("##tabs", 0.0, lay.page_h, w, lay.tabs_h, true, |f| {
                    go_to = self.tab_bar(f, 0.0, lay.page_h, w, lay.tabs_h, current);
                });
            }
            if fade > 0.01 {
                f.layer("##fade", 0.0, 0.0, w, lay.page_h, self.k.l.page.alpha(fade), |_| {});
            }
            if drawer_shown {
                self.draw_drawer(f, w, h);
            }
        } else {
            let side = SIDEBAR_W;
            let mut dest = None;
            f.panel("##side", 0.0, 0.0, side, h, true, |f| {
                dest = self.sidebar(f, side, h);
            });
            if let Some(d) = dest {
                self.go_dest(d);
            }
            let col = (w - side - 2.0 * 32.0).min(760.0);
            f.panel("##page", side + dx, 0.0, w - side, h, false, |f| {
                self.k.col = col;
                if self.editor_takes_page() {
                    self.editor_screen(f, side + dx, 0.0, w - side, h, 8.0);
                    return;
                }
                let x = side + dx + 32.0;
                let head = self.header(f, x, 16.0, col);
                let pad = self.child_pad;
                f.set_cursor(x - pad, 16.0 + head);
                self.child_at = x - pad;
                let footer = if chat { self.composer_height() + 8.0 } else { 0.0 };
                f.scroll("##body", col + 8.0 + 2.0 * pad, (h - 16.0 - head - footer).max(80.0), |f| self.body_with_pull(f));
                if chat {
                    self.chat_composer(f, x, h - footer, col);
                }
            });
            if fade > 0.01 {
                f.layer("##fade", side, 0.0, w - side, h, self.k.l.page.alpha(fade), |_| {});
            }
        }
        self.draw_sheet(f, w, h);
        self.draw_viewer(f, w, h);
        self.draw_toast(f, w, h);
        if let Some(i) = go_to {
            self.haptic(0);
            self.tap(SECTIONS[i].0);
        }
    }

    /// Go to a place the side menu or the PC's sidebar lists (the side menu closes).
    pub(super) fn go_dest(&mut self, d: Dest) {
        self.drawer.hide(self.now);
        self.haptic(0);
        if self.nav.go_to(d) {
            self.motion = Some((Motion::Tab, self.now));
            self.pull_start = None;
            if let Dest::Page(p) = d {
                self.opened(p);
            }
        } else {
            self.pending_top = true;
        }
    }

    /// The swipes from the left edge on a phone: on a page that has Back it goes back; on a section's first page it pulls the side
    /// menu out (and a drag on the open menu pushes it back). None while the touch editor fills the page.
    fn gestures(&mut self, f: &mut Frame, w: f32) {
        let (px, _py, down) = f.pointer();
        self.prev_down = self.was_down;
        let pressed_now = down && !self.was_down;
        // no edge swipe inside the touch editor: its Scene view owns the fingers (it has its own Back)
        let free = self.phone && self.active_sheet().is_none() && (self.drawer.open || !self.editor_takes_page());
        if free && pressed_now && self.swipe.is_none() && self.drawer_swipe.is_none() {
            if self.drawer.open && !self.drawer.busy(self.now) {
                self.drawer_swipe = Some((px, self.now, true));
            } else if !self.drawer.open && px < EDGE {
                if self.nav.can_go_back() {
                    self.swipe = Some((px, self.now));
                } else {
                    self.drawer_swipe = Some((px, self.now, false));
                }
            }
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
        if let Some((sx, t0, from_open)) = self.drawer_swipe {
            let dw = drawer_width(w);
            let dx = px - sx;
            if down {
                // it follows the finger once the finger has really moved (a tap on the open menu stays a tap)
                if self.drawer.dragging() || dx.abs() > 8.0 {
                    self.drawer.follow(if from_open { 1.0 + dx.min(0.0) / dw } else { dx / dw });
                }
            } else {
                if self.drawer.dragging() {
                    let was = self.drawer.open;
                    self.drawer.let_go(dx, self.now - t0, self.now);
                    if self.drawer.open != was {
                        self.haptic(0);
                    }
                }
                self.drawer_swipe = None;
            }
        }
        self.was_down = down;
    }

    /// The page's data is still being read (the pull's spinner stays until it is there).
    fn page_loading(&self) -> bool {
        let social = self.signed_in() && !self.social.fresh;
        match self.nav.page() {
            Page::Main => matches!(self.nav.section, Section::Home | Section::Profile) && social,
            Page::Friends | Page::Notifications => social,
            Page::Messages => self.signed_in() && !self.chats.fresh,
            Page::Chat => !self.chats.open_fresh,
            Page::Servers => !self.servers.fresh,
            Page::Forums | Page::ForumSection => !self.forums.fresh,
            Page::ForumThread => !self.forums.posts_fresh,
            _ => false,
        }
    }

    /// The page's body with pull to refresh at its top: a finger dragging the page down at its top (or the pointer pressed at the
    /// top of a page with nothing to scroll) pulls the spinner out with it; let go past the line, the page refreshes once and the
    /// spinner turns until the new data is there.
    fn body_with_pull(&mut self, f: &mut Frame) {
        if self.pending_top {
            f.set_scroll_y(0.0);
            self.pending_top = false;
        }
        let can_pull = match self.nav.page() {
            Page::Main => !self.editor_takes_page() && (self.nav.section != Section::Profile || self.signed_in()),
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
        self.scrolled = f.scroll_y() > 0.5;
        let now = self.now;
        if can_pull && !self.k.blocked {
            let touch = f.touch_pull();
            let (px, py, down) = f.pointer();
            let inside = px >= cx && px <= cx + self.k.col && py >= cy;
            if down && !self.prev_down && inside && f.scroll_y() <= 0.5 && self.swipe.is_none() && self.drawer_swipe.is_none() {
                self.pull_start = Some(py);
            }
            let (d, held, released) = if touch.held || touch.released {
                self.pull_start = None; // a finger scrolling the page: OkayUI's pull, not the pointer's
                (touch.distance, touch.held, touch.released)
            } else {
                pointer_pull(self.pull_start, py, down)
            };
            if !down {
                self.pull_start = None;
            }
            self.pull.feed(d, held, released, now);
        } else {
            self.pull.feed(0.0, false, false, now);
        }
        if self.pull.take_refresh(now) {
            self.refresh_all();
        }
        let loading = self.page_loading();
        self.pull.loaded(loading, now);
        let gap = self.pull.gap(now);
        if gap > 0.5 {
            // the content moves down with the finger (with resistance), and the spinner shows in the gap
            let mid = cx + self.k.col * 0.5;
            let r = 11.0;
            let ycen = cy + (gap * 0.5).max(r + 4.0).min(gap - r * 0.2);
            let reach = self.pull.reach();
            let turning = self.pull.refreshing();
            spinner(f, mid, ycen, r, reach.max(if turning { 1.0 } else { 0.0 }), turning, now, &self.k.l);
            f.reserve(self.k.col, gap);
        }
        self.body(f);
    }

    /// A pull at the top: the launcher's lists and the account's are read again (each page reads its own on its next frames).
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
    }

    /// The page's heading: one compact row (the side menu's button on a section's first page on a phone, Back on a page opened
    /// over it), the title, and the page's actions at the right. Returns its height.
    fn header(&mut self, f: &mut Frame, x: f32, y: f32, w: f32) -> f32 {
        let k = self.k;
        let row = HEADER_H;
        let cy = y + row * 0.5;
        let mut tx = x;
        if self.nav.can_go_back() && self.nav.page() != Page::Delete {
            let hit = k.hit(f, "##back", x - 8.0, y, 44.0, row);
            let c = if hit.held { k.l.accent_pressed } else { k.l.accent };
            if hit.held {
                f.fill_circle(x + 12.0, cy, 20.0, k.l.fill);
            }
            f.icon(Icon::ChevronLeft, x + 12.0, cy, 24.0, c);
            if hit.pressed {
                self.back();
            }
            tx = x + 40.0;
        } else if self.phone {
            if k.icon_button(f, "##menu", x + 12.0, cy, 44.0, Icon::Menu, k.l.text, None, true) {
                self.drawer.show(self.now);
                self.haptic(0);
            }
            if self.new_count() > 0 {
                f.fill_circle(x + 24.0, cy - 10.0, 4.5, k.l.danger); // something new inside the menu
            }
            tx = x + 44.0;
        }
        let size = if self.phone { text::TITLE + 2.0 } else { 28.0 };
        let shown = if self.nav.page() == Page::Delete { self.nav.parent().unwrap_or(Page::Main) } else { self.nav.page() };
        let right = x + w - 20.0;
        let actions = self.header_actions_width();
        if shown != Page::SignIn {
            // a name (a person's, a section's) can be long: cut to the room left beside the actions at the right
            let title = super::style::fit(&self.page_title(shown), (right + 20.0 - actions) - tx - 8.0, |t| f.measure(t, size).0);
            k.strong(f, tx, cy - size * 0.62, &title, k.l.text, size);
        }
        match self.nav.section {
            Section::Home if self.signed_in() && self.nav.page() == Page::Main => {
                let name = self.display_name();
                let unread = if self.social.fresh { self.social.unread() } else { 0 };
                if k.icon_button(f, "##chats", right - 92.0, cy, 44.0, Icon::Chat, k.l.text, None, true) {
                    self.go(Section::Messages);
                }
                if let Some(b) = badge_text(self.chats.unread.max(0) as usize) {
                    self.badge(f, right - 80.0, cy - 12.0, &b);
                }
                if k.icon_button(f, "##bell", right - 46.0, cy, 44.0, Icon::Bell, k.l.text, None, true) {
                    self.open(Page::Notifications);
                }
                if unread > 0 {
                    f.fill_circle(right - 36.0, cy - 10.0, 5.0, k.l.danger);
                }
                let hit = k.hit(f, "##me", right - 20.0, cy - 22.0, 44.0, 44.0);
                k.avatar(f, right + 2.0, cy, if hit.held { 15.0 } else { 16.0 }, &name);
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
        row + space::S
    }

    /// The room the actions at the header's right take (for cutting the title).
    fn header_actions_width(&self) -> f32 {
        match (self.nav.section, self.nav.page()) {
            (Section::Home, Page::Main) if self.signed_in() => 136.0,
            _ => 48.0,
        }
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

    /// The count to show beside a place in the side menu and the sidebar.
    fn dest_count(&self, d: Dest) -> usize {
        if !self.signed_in() {
            return 0;
        }
        let fresh = self.social.fresh;
        match d {
            Dest::Section(Section::Messages) => self.chats.unread.max(0) as usize,
            Dest::Page(Page::Notifications) if fresh => self.social.unread(),
            Dest::Page(Page::Friends) if fresh => self.social.incoming().len(),
            _ => 0,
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

    /// The tab bar: an icon over each section's name across the whole bar (each tab is its full width and [`TAB_BAR`] points tall
    /// to tap), slightly lighter than the page with a hairline on top; the chosen one in the accent with a soft pill behind its
    /// icon; a count on Profile when something is new.
    fn tab_bar(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, current: usize) -> Option<usize> {
        let k = self.k;
        f.fill_rect(x, y, w, h, k.l.elevated, 0.0);
        f.line(x, y, x + w, y, k.l.line, 1.0);
        let tw = w / SECTIONS.len() as f32;
        let badge = badge_text(self.new_count());
        let mut r = None;
        for (i, (sec, name)) in SECTIONS.iter().enumerate() {
            let tx = x + tw * i as f32;
            let hit = k.hit(f, &format!("##tab{}", i), tx, y, tw, TAB_BAR);
            let on = i == current;
            let c = if on { k.l.accent } else { k.l.dim };
            let mid = tx + tw * 0.5;
            let icon_y = y + 17.0 + if hit.held { 1.0 } else { 0.0 };
            let pill = (tw - 8.0).min(56.0);
            if on || hit.held {
                f.fill_rect(mid - pill * 0.5, icon_y - 13.0, pill, 26.0, if on { k.l.tonal } else { k.l.fill }, radius::PILL);
            }
            f.icon(section_icon(*sec), mid, icon_y, 21.0, c);
            let lw = k.width(f, name, 11.0);
            if on {
                k.strong(f, mid - lw * 0.5, y + 33.0, name, c, 11.0);
            } else {
                f.draw_text(mid - lw * 0.5, y + 33.0, name, c, 11.0);
            }
            if *sec == Section::Profile {
                if let Some(b) = badge.as_deref() {
                    self.badge(f, mid + 14.0, y + 7.0, b);
                }
            } else if *sec == Section::Messages && self.signed_in() {
                if let Some(b) = badge_text(self.chats.unread.max(0) as usize) {
                    self.badge(f, mid + 14.0, y + 7.0, &b); // the unread messages
                }
            }
            if hit.pressed {
                r = Some(i);
            }
        }
        r
    }

    /// The places (the side menu's and the PC sidebar's one list, [`DESTINATIONS`]) as rows `row` points tall from (x, y), `w`
    /// wide: an icon, the name, a count; the place shown is marked; a line after the sections. Which was tapped.
    fn dest_list(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, row: f32) -> Option<Dest> {
        let k = self.k;
        let shown = self.nav.current_dest();
        let live = self.menu_live();
        let mut cy = y;
        let mut r = None;
        for (i, d) in DESTINATIONS.iter().enumerate() {
            let hit = if live { f.hit(&format!("##dest{}", i), x, cy, w, row) } else { Default::default() };
            let on = shown == Some(*d);
            if on || hit.held {
                f.fill_rect(x, cy + 2.0, w, row - 4.0, if on { k.l.tonal } else { k.l.fill }, radius::MEDIUM);
            }
            let ic = if on { k.l.accent } else { k.l.dim };
            f.icon(dest_icon(*d), x + 24.0, cy + row * 0.5, 21.0, ic);
            let tc = if on { k.l.accent } else { k.l.text };
            k.strong(f, x + 48.0, cy + row * 0.5 - text::BODY * 0.62, d.name(), tc, text::BODY);
            if let Some(b) = badge_text(self.dest_count(*d)) {
                self.badge(f, x + w - 22.0, cy + row * 0.5, &b);
            }
            if hit.pressed {
                r = Some(*d);
            }
            cy += row;
            if d.last_section() {
                f.line(x + 12.0, cy + 4.0, x + w - 12.0, cy + 4.0, k.l.line, 1.0);
                cy += 9.0;
            }
        }
        r
    }

    /// Who is signed in, as a row (`h` tall) at the top of the side menu and the bottom of the sidebar; signed out, Sign in.
    /// True when tapped (the profile, or the sign-in page).
    fn account_row(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32) -> bool {
        let k = self.k;
        let hit = if self.menu_live() { f.hit("##who", x, y, w, h) } else { Default::default() };
        if hit.held {
            f.fill_rect(x, y, w, h, k.l.fill, radius::MEDIUM);
        }
        let cy = y + h * 0.5;
        match self.account.as_ref().filter(|a| a.signed_in()).map(|a| a.username()) {
            Some(u) => {
                let name = self.display_name();
                k.avatar(f, x + 28.0, cy, 20.0, &name);
                let n = super::style::fit(&name, w - 70.0, |t| f.measure(t, text::HEADLINE).0);
                k.strong(f, x + 58.0, cy - 20.0, &n, k.l.text, text::HEADLINE);
                let handle = super::style::fit(&format!("@{}", u), w - 70.0, |t| f.measure(t, text::CAPTION).0);
                f.draw_text(x + 58.0, cy + 3.0, &handle, k.l.dim, text::CAPTION);
            }
            None => {
                f.fill_circle(x + 28.0, cy, 20.0, k.l.fill);
                f.icon(Icon::Person, x + 28.0, cy, 22.0, k.l.dim);
                k.strong(f, x + 58.0, cy - 20.0, "Sign in", k.l.accent, text::HEADLINE);
                f.draw_text(x + 58.0, cy + 3.0, "Friends, messages, your games", k.l.dim, text::CAPTION);
            }
        }
        hit.pressed
    }

    /// The side menu's and the sidebar's rows take taps (not while a sheet lies over them).
    fn menu_live(&self) -> bool {
        self.active_sheet().is_none()
    }

    /// The account row was tapped: the profile, or the sign-in page.
    fn account_tapped(&mut self) {
        if self.signed_in() {
            self.go_dest(Dest::Section(Section::Profile));
        } else {
            self.drawer.hide(self.now);
            self.open(Page::SignIn);
        }
    }

    /// The PC's sidebar: the mark and the name, the places ([`App::dest_list`], the side menu's list), and who is signed in at the
    /// bottom. The place tapped.
    fn sidebar(&mut self, f: &mut Frame, w: f32, h: f32) -> Option<Dest> {
        let k = self.k;
        f.fill_rect(0.0, 0.0, w, h, k.l.card, 0.0);
        f.line(w - 0.5, 0.0, w - 0.5, h, k.l.line, 1.0);
        f.mark(36.0, 40.0, 34.0);
        k.strong(f, 62.0, 27.0, "OkaySpace", k.l.text, 19.0);
        let sub = if self.device == super::nav::Device::Web { "Test version" } else { "Your games and projects" };
        f.draw_text(62.0, 50.0, sub, k.l.dim, text::CAPTION);
        let row = ((h - 84.0 - 76.0 - 9.0) / DESTINATIONS.len() as f32).clamp(34.0, 44.0);
        let d = self.dest_list(f, 12.0, 78.0, w - 24.0, row);
        let y = h - 72.0;
        f.line(16.0, y, w - 16.0, y, k.l.line, 1.0);
        if self.account_row(f, 12.0, y + 8.0, w - 24.0, 56.0) {
            self.account_tapped();
        }
        d
    }

    /// The phone's side menu: it slides in from the left over a dim (a tap on the dim, Back or Escape closes it), with who is
    /// signed in at the top and the places under it.
    fn draw_drawer(&mut self, f: &mut Frame, w: f32, h: f32) {
        let a = self.drawer.amount(self.now);
        let dw = drawer_width(w);
        let x0 = -dw * (1.0 - a);
        let l = self.k.l;
        let mut close = false;
        f.layer("##drawerdim", 0.0, 0.0, w, h, l.scrim.alpha(a), |f| {
            let (px, _, _) = f.pointer();
            if f.hit("##drawerdimhit", 0.0, 0.0, w, h).pressed && px > x0 + dw {
                close = true;
            }
        });
        let mut dest = None;
        let mut who = false;
        f.layer("##drawer", x0, 0.0, dw, h, Rgba(0), |f| {
            f.fill_rect(x0, 0.0, dw, h, l.elevated, 0.0);
            f.line(x0 + dw - 0.5, 0.0, x0 + dw - 0.5, h, l.line, 1.0);
            let [_, st, _, sb] = self.safe;
            let top = if st > 0.0 { st } else { 12.0 } + 8.0;
            who = self.account_row(f, x0 + 12.0, top, dw - 24.0, 64.0);
            let y = top + 64.0 + 8.0;
            f.line(x0 + 24.0, y, x0 + dw - 24.0, y, l.line, 1.0);
            let room = h - y - 12.0 - sb.max(8.0) - 9.0;
            let row = (room / DESTINATIONS.len() as f32).clamp(40.0, 50.0);
            dest = self.dest_list(f, x0 + 12.0, y + 8.0, dw - 24.0, row);
        });
        if who {
            self.account_tapped();
        } else if let Some(d) = dest {
            self.go_dest(d);
        } else if close {
            self.drawer.hide(self.now);
        }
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
        // with the keyboard up the sheet sits on it (lifted by its height, no home-bar room under it) and is no taller than the
        // room left above it; its content scrolls
        let kb = if self.phone { self.keyboard } else { 0.0 };
        let below = if kb > 0.0 { 0.0 } else { sb };
        let (full, sy, slide) = sheet_frame(h, st, kb, head + content + pad + if self.phone { below } else { 0.0 }, p, self.phone);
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
        let bottom = if self.phone {
            let chat = self.nav.page() == Page::Chat;
            let lay = phone_layout(h, self.safe[1], self.safe[3], self.keyboard, if chat { self.composer_height() } else { 0.0 });
            lay.body_bottom - 12.0
        } else {
            h - 24.0
        };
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
        Section::Create => Icon::Pencil,
        Section::Messages => Icon::Chat,
        Section::Profile => Icon::Person,
    }
}

pub fn sheet_title(s: Sheet) -> &'static str {
    match s {
        Sheet::NewScene => "New project",
        Sheet::AddObject => "Add an object",
        Sheet::EditorMore => "More",
        Sheet::EditorChoice => "Choose one",
        Sheet::Delete => "Delete account",
        Sheet::Actions => "Options",
        Sheet::Report => "Report",
        Sheet::Cloud(c) => c.title(),
        Sheet::Message => "Message",
        Sheet::ChatOptions => "Conversation",
        Sheet::Members => "People",
        Sheet::Rename => "Rename group",
        Sheet::NewChat => "New message",
        Sheet::Attach => "Send a photo or file",
        Sheet::Forward => "Forward to",
        Sheet::MessageInfo => "Message details",
    }
}

/// A sheet's height and top on a screen `h` tall (notch `top`), with the keyboard covering `keyboard` points, holding `want`
/// points, `p` (0..1) of the way up; a PC's is a centred card that drops 24 points as it comes in. (height, top, drop)
pub fn sheet_frame(h: f32, top: f32, keyboard: f32, want: f32, p: f32, phone: bool) -> (f32, f32, f32) {
    let full = want.min(h - top - 24.0 - keyboard).max(120.0);
    if phone {
        (full, h - keyboard - full * p, 0.0)
    } else {
        (full, (h - full) * 0.45, 24.0 * (1.0 - p))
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
    fn phone_layouts() {
        // an iPhone (844 tall, notch 47, home bar 34): the tab bar is 50 points over the home bar
        let l = phone_layout(844.0, 47.0, 34.0, 0.0, 0.0);
        assert_eq!((l.top, l.tabs_h, l.page_h, l.body_bottom), (47.0, 84.0, 760.0, 760.0));
        // the keyboard up: no tab bar, the content ends on the keyboard
        let k = phone_layout(844.0, 47.0, 34.0, 336.0, 0.0);
        assert_eq!((k.tabs_h, k.page_h, k.body_bottom), (0.0, 844.0, 508.0));
        // a conversation: no tab bar, the message box pinned over the home bar, then over the keyboard
        let c = phone_layout(844.0, 47.0, 34.0, 0.0, COMPOSER_H);
        assert_eq!((c.tabs_h, c.body_bottom), (0.0, 844.0 - 34.0 - COMPOSER_H));
        let ck = phone_layout(844.0, 47.0, 34.0, 336.0, COMPOSER_H);
        assert_eq!(ck.body_bottom, 844.0 - 336.0 - COMPOSER_H);
        // no notch: a little room at the top
        assert_eq!(phone_layout(700.0, 0.0, 0.0, 0.0, 0.0).top, 12.0);
    }

    #[test]
    fn sheets_sit_on_the_keyboard() {
        let (full, y, _) = sheet_frame(844.0, 47.0, 0.0, 400.0, 1.0, true);
        assert_eq!((full, y), (400.0, 444.0));
        let (full, y, _) = sheet_frame(844.0, 47.0, 336.0, 400.0, 1.0, true);
        assert_eq!((full, y), (400.0, 108.0)); // lifted by the keyboard
        let (full, y, _) = sheet_frame(844.0, 47.0, 336.0, 700.0, 1.0, true);
        assert_eq!(full, 844.0 - 47.0 - 24.0 - 336.0); // capped to the room above the keyboard
        assert_eq!(y, 47.0 + 24.0);
        let (_, y0, _) = sheet_frame(844.0, 47.0, 0.0, 400.0, 0.0, true);
        assert_eq!(y0, 844.0); // closed: below the screen
    }

    #[test]
    fn splitting() {
        assert_eq!(split(358.0, 2), 175.0);
        assert_eq!(split(358.0, 1), 358.0);
    }
}
