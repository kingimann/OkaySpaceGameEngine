//! The app's frame around the pages: on a phone the header under the safe area (Back with the page under's name, or the side
//! menu's button; the small title; actions at the right), the page with its large title that folds into the header as it
//! scrolls, and the tab bar with icons above the home bar; on a PC a sidebar. And what moves ([`super::motion`]): a page pushed
//! slides in from the right over the one before it, which moves a third as far and dims; Back slides it out again; a swipe
//! from the left edge drags the page with the finger, the page under it showing, and finishes or springs back when let go;
//! sections fade quickly; a pull at the top refreshes; the side menu follows the finger both ways; sheets rise from the bottom
//! over a dimmed page (a centred card on a PC) and can be dragged down to close; toasts say what happened. Every page keeps
//! its own scroll position. Drawn with [`super::kit`] and [`super::style`].

#[cfg(test)]
use super::community::COMPOSER_H;
use super::gesture::{drawer_width, pointer_pull, SheetDrag, SheetLetGo};
use super::kit::Kit;
use super::motion::{collapse, commits, slide_frame, Anim, ScrollMemory, Tracker};
use super::nav::{badge_text, Dest, Nav, Page, Section, DESTINATIONS, SECTIONS};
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
    /// The sticker grid.
    Stickers,
    /// Send later: choose when the words in the box go.
    SendLater,
    /// The messages waiting to be sent in a conversation, each with Cancel.
    Scheduled,
    /// A conversation row held down in the list: pin, mute, archive, mark unread.
    ChatRow,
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

/// How far from the left edge a back swipe (or the side menu's swipe) starts.
pub const EDGE: f32 = 24.0;
/// The large title's height at the top of a page's content (it folds into the header as the page scrolls).
pub const LARGE_H: f32 = 48.0;

/// What moves between frames on a phone: the two pages of a push, a pop or a back swipe, the fingers dragging the page, the
/// side menu or a sheet, each page's scroll position, a scroll to the top and content fading in over its placeholders.
#[derive(Clone, Debug, Default)]
pub struct Stage {
    /// The other page of a push, a pop or a back swipe (where it is: the nav it was drawn with), while it shows.
    pub other: Option<Nav>,
    /// The page shown is the one on top (a push, a swipe); false while the page left slides off over it (a pop).
    pub top_is_current: bool,
    /// How far the page on top is off to the right (0 covering the screen .. 1 gone).
    pub slide: Anim,
    /// The last page motion seen (a new one starts a slide).
    seen: Option<(Motion, f64)>,
    /// What was shown at the start of this frame (the page a slide starts from).
    drawn: Nav,
    /// A back swipe let go past the line: where and how fast, for the pop's spring.
    release: Option<(f32, f32)>,
    /// A back swipe: where it started, and the finger's speed.
    swipe: Option<(f32, Tracker)>,
    /// The side menu's drag: where it started, the finger's speed, whether the menu was open.
    drawer_swipe: Option<(f32, Tracker, bool)>,
    /// A sheet dragged down by its top: where the finger pressed and its speed; the drag; how long the closing slide takes.
    sheet_grab: Option<(f32, Tracker)>,
    pub sheet_drag: SheetDrag,
    pub sheet_close_len: f64,
    /// Each page's scroll position (headers fold by it), and a page opened afresh (it starts at its top).
    pub scroll: ScrollMemory,
    fresh: Option<String>,
    /// A scroll to the top under way: from where, since when.
    to_top: Option<(f32, f64)>,
    /// The page's data arrived (it had shown placeholders): when, for the fade in. And whether it was loading last frame.
    arrived: Option<f64>,
    was_loading: Option<String>,
    /// Screenshots: a scroll position forced on the page (--scroll).
    pub forced_scroll: Option<f32>,
}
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
        Dest::Page(Page::Community) => Icon::Sparkle,
        Dest::Page(Page::Marketplace) => Icon::Cube,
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
        self.stage.sheet_drag.reset();
        self.stage.sheet_grab = None;
        if s == Sheet::Delete {
            self.open(Page::Delete);
            return;
        }
        self.sheet = Some(s);
        self.sheet_t0 = if self.reduce_motion { self.now - motion::SHEET } else { self.now };
        self.sheet_closing = None;
        self.haptic(0);
    }
    pub(super) fn close_sheet(&mut self) {
        if self.active_sheet().is_some() && self.sheet_closing.is_none() {
            self.sheet_closing = Some(self.now);
            self.stage.sheet_close_len = super::motion::length(super::motion::Kind::Sheet, self.reduce_motion) * 0.8;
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
        self.stage.sheet_drag.reset();
        self.stage.sheet_grab = None;
    }

    /// The signed-in person's name as others see it (the display name once the profile is read, else the username): the
    /// avatar's initials and colour are worked out from it everywhere.
    pub(super) fn display_name(&self) -> String {
        match &self.profile.loaded {
            Some(p) if !p.display_name.is_empty() => p.display_name.clone(),
            _ => self.who(),
        }
    }

    /// Back one page (the button, the swipe): the page slides off to the right, the one under it comes back.
    pub(super) fn back(&mut self) {
        if self.nav.back() {
            self.motion = Some((Motion::Pop, self.now));
        }
    }

    /// The pointer: OkayUI's, or a scripted drag on runs that take pictures of a gesture half way (--drag).
    pub(super) fn pointer(&self, f: &Frame) -> (f32, f32, bool) {
        if let Some(d) = self.drag_script {
            let n = self.frames as f32 + 1.0; // this frame's number
            let [x0, y0, x1, y1, f0, f1] = d.0;
            if n >= f0 && n <= f1 {
                let t = if f1 > f0 { (n - f0) / (f1 - f0) } else { 1.0 };
                return (x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, true);
            }
            if n > f1 {
                return (x1, y1, d.1);
            }
        }
        f.pointer()
    }

    /// One frame of the whole app.
    pub(super) fn draw(&mut self, f: &mut Frame) {
        self.work_frame(); // an answer from the reading thread comes back first (work.rs)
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
        self.pump_scheduled(); // Messages: anything scheduled whose time has come goes now (chatextras.rs)
        if let Some(t) = self.sheet_closing {
            if progress(self.now, t, self.stage.sheet_close_len) >= 1.0 {
                self.finish_closing();
            }
        }
        self.safe = f.safe_area();
        self.keyboard = f.keyboard_inset();
        f.set_phone_scroll_bars(self.phone);
        self.reduce_motion = crate::appearance().reduce_motion;
        let mut k = Kit::new(f, self.phone, self.now);
        k.still = self.reduce_motion;
        self.drawer.still = self.reduce_motion;
        let drawer_shown = self.phone && self.drawer.shown(self.now);
        k.blocked = self.active_sheet().is_some() || drawer_shown;
        self.k = k;
        if f.back_pressed() {
            self.back_key();
        }
        // a page opened or closed last frame starts its slide; a back swipe let go this frame starts its own
        self.sync_slide();
        self.gestures(f, w);
        self.sync_slide();
        self.stage.drawn = self.nav.clone();
        let current = self.nav.section_index();
        let mut go_to = None;
        let (dx, fade) = match self.motion {
            // a phone slides two pages (the stage); a PC slides the one page in and fades between sections
            Some((m, t0)) if !self.phone || m == Motion::Tab || self.reduce_motion => {
                let kind = if m == Motion::Tab { super::motion::Kind::Section } else { super::motion::Kind::Page };
                let len = super::motion::length(kind, self.reduce_motion);
                let p = progress(self.now, t0, len);
                if p >= 1.0 {
                    self.motion = None;
                }
                let m = if self.reduce_motion { Motion::Tab } else { m };
                let (dx, fade) = motion_frame(m, p, if self.phone { w } else { w - SIDEBAR_W });
                (dx, fade * 0.75) // never quite blank: the new page shows through at once
            }
            _ => (0.0, 0.0),
        };
        let chat = self.nav.page() == Page::Chat;
        if self.phone {
            let [_, st, _, sb] = self.safe;
            let kb = self.keyboard;
            let lay = phone_layout(h, st, sb, kb, if chat { self.composer_height() } else { 0.0 });
            f.panel("##stage", 0.0, 0.0, w, h, false, |f| {
                go_to = self.stage_pages(f, w, h, current);
            });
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
                let head = self.header(f, x, 16.0, col, 1.0);
                let pad = self.child_pad;
                f.set_cursor(x - pad, 16.0 + head);
                self.child_at = x - pad;
                let footer = if chat { self.composer_height() + 8.0 } else { 0.0 };
                f.scroll("##body", col + 8.0 + 2.0 * pad, (h - 16.0 - head - footer).max(80.0), |f| self.body_with_pull(f, false));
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

    /// A page motion that started since it was last looked at begins its slide (a phone): pushed, the new page comes in over
    /// the one shown before; popped, the page left slides off over the one under it (on a spring from where a back swipe let
    /// go). A finished slide ends.
    fn sync_slide(&mut self) {
        if self.motion != self.stage.seen {
            self.stage.seen = self.motion;
            let release = self.stage.release.take();
            if let Some((m, t0)) = self.motion {
                if m == Motion::Push {
                    // a page opened afresh starts at its top
                    let key = self.nav.key();
                    self.stage.scroll.forget_from(&key);
                    self.stage.fresh = Some(key);
                }
                let slides = self.phone && !self.reduce_motion && m != Motion::Tab;
                self.stage.other = None;
                if slides {
                    self.stage.other = Some(self.stage.drawn.clone());
                    self.stage.top_is_current = m == Motion::Push;
                    self.stage.slide = match (m, release) {
                        (Motion::Push, _) => Anim::Ease { from: 1.0, to: 0.0, t0, len: motion::PUSH },
                        (_, Some((at, v))) => Anim::Spring(super::motion::Spring::new(at, 1.0, v, t0)),
                        _ => Anim::Ease { from: 0.0, to: 1.0, t0, len: motion::PUSH },
                    };
                }
            }
        }
        let sliding = matches!(self.motion, Some((Motion::Push | Motion::Pop, _))) && self.phone && !self.reduce_motion;
        if sliding && self.stage.other.is_none() {
            // nothing to slide (no page was shown before it): the page is simply there
            self.motion = None;
            self.stage.seen = None;
        }
        if self.stage.other.is_some() && self.stage.slide.done(self.now) {
            self.stage.other = None;
            self.stage.slide = Anim::Still(0.0);
            if matches!(self.motion, Some((Motion::Push | Motion::Pop, _))) {
                self.motion = None;
                self.stage.seen = None;
            }
        }
    }

    /// A phone's pages inside the stage: the page shown, and while a slide runs the other page under or over it (the one under
    /// moved a third as far and dimmed, a soft shadow along the top one's left edge), with the tab bar on whichever has one.
    /// The tab tapped.
    fn stage_pages(&mut self, f: &mut Frame, w: f32, h: f32, current: usize) -> Option<usize> {
        let [_, st, _, sb] = self.safe;
        let kb = self.keyboard;
        let composer = self.composer_height();
        let tabs_of = |n: &Nav| phone_layout(h, st, sb, kb, if n.page() == Page::Chat { composer } else { 0.0 }).tabs_h > 0.0;
        let mut go_to = None;
        let Some(other) = self.stage.other.clone() else {
            self.page_at(f, 0.0, w, h, true);
            if tabs_of(&self.nav) {
                go_to = self.tab_bar_at(f, 0.0, w, h, current);
            }
            return go_to;
        };
        let t = self.stage.slide.value(self.now);
        let fr = slide_frame(t, w);
        let (cur_x, other_x) = if self.stage.top_is_current { (fr.top_x, fr.under_x) } else { (fr.under_x, fr.top_x) };
        // the tab bar goes with a page that has one when the page shown has none (a conversation), else it stays put
        let cur_tabs = tabs_of(&self.nav);
        let other_tabs = !cur_tabs && tabs_of(&other);
        let other_section = other.section_index();
        let live_on_top = self.stage.top_is_current;
        // a tab bar that stays put goes over both pages (never dimmed), unless the page on top covers it (a conversation leaving)
        let bar_last = cur_tabs && (live_on_top || tabs_of(&other));
        let mut draw = |app: &mut App, f: &mut Frame, live: bool| {
            if live {
                app.page_at(f, cur_x, w, h, true);
                if cur_tabs && !bar_last {
                    go_to = app.tab_bar_at(f, 0.0, w, h, current);
                }
            } else {
                app.other_page(f, &other, other_x, w, h);
                if other_tabs {
                    app.tab_bar_at(f, other_x, w, h, other_section);
                }
            }
        };
        draw(self, f, !live_on_top);
        // the page under darkens as it is covered, and the top page casts a soft shadow onto it
        let top_x = fr.top_x;
        if fr.dim > 0.002 && top_x > 0.5 {
            f.fill_rect(0.0, 0.0, top_x, h, Rgba::rgba(0, 0, 0, 255).alpha(fr.dim), 0.0);
            for i in 0..6 {
                let a = 0.06 * (1.0 - i as f32 / 6.0) * (1.0 - t);
                f.fill_rect(top_x - (i + 1) as f32 * 2.0, 0.0, 2.0, h, Rgba::rgba(0, 0, 0, 255).alpha(a), 0.0);
            }
        }
        draw(self, f, live_on_top);
        if bar_last {
            go_to = self.tab_bar_at(f, 0.0, w, h, current);
        }
        go_to
    }

    /// The page another nav shows (the other page of a slide), drawn as it was left and taking no taps.
    fn other_page(&mut self, f: &mut Frame, other: &Nav, x: f32, w: f32, h: f32) {
        let live = std::mem::replace(&mut self.nav, other.clone());
        let k = self.k;
        let m = self.motion;
        let (scrolled, pad, at) = (self.scrolled, self.child_pad, self.child_at);
        self.k.blocked = true;
        if m.is_none() {
            // read_now waits while anything moves: no read that waits for the server starts under a finger
            self.motion = Some((Motion::Push, self.now));
        }
        self.page_at(f, x, w, h, false);
        // whatever drawing it did to where the app is (nothing: it took no taps) is dropped with it
        self.nav = live;
        self.k = k;
        self.motion = m;
        self.scrolled = scrolled;
        self.child_pad = pad;
        self.child_at = at;
    }

    /// One phone page at `x` (the nav shown's): its own region (so its scroll position and its boxes are its own whichever
    /// role it has), the header, the scrolling body under it, a conversation's message box. `live`: the page that takes taps.
    fn page_at(&mut self, f: &mut Frame, x: f32, w: f32, h: f32, live: bool) {
        let [_, st, _, sb] = self.safe;
        let chat = self.nav.page() == Page::Chat;
        let lay = phone_layout(h, st, sb, self.keyboard, if chat { self.composer_height() } else { 0.0 });
        let key = self.nav.key();
        let large = self.shown_page().large_title();
        let id = format!("##pg:{}", key);
        f.panel(&id, x, 0.0, w, lay.page_h, false, |f| {
            f.fill_rect(x, 0.0, w, lay.page_h, self.k.l.page, 0.0);
            let (lead, col) = page_column(w);
            self.k.col = col;
            if self.editor_takes_page() {
                // the touch editor fills the page (editor/screen.rs), ending on the keyboard while one is up so the box
                // being typed in (Object Settings) stays above it. Only the live one: the editor runs its scene once a frame
                // and owns the fingers, so as the other page of a slide it is just its background.
                if live {
                    self.editor_screen(f, x, 0.0, w, lay.body_bottom, lay.top);
                }
                return;
            }
            let scroll = self.stage.scroll.get(&key);
            let fold = if large { collapse(scroll, LARGE_H) } else { 1.0 };
            let head = self.header(f, x + lead, lay.top, col, fold);
            // the scrolling column (its own inner margin taken back, 8 points on the right for the slim scroll bar), ending
            // above the keyboard, the box pinned under a conversation, or the tab bar
            let pad = self.child_pad;
            let body_top = lay.top + head;
            f.set_cursor(x + lead - pad, body_top);
            self.child_at = x + lead - pad;
            let body_h = (lay.body_bottom - body_top).max(80.0);
            f.scroll("##body", col + 8.0 + 2.0 * pad, body_h, |f| {
                if live {
                    if let Some(y) = self.stage.forced_scroll {
                        f.set_scroll_y(y);
                    } else if self.stage.fresh.as_deref() == Some(key.as_str()) {
                        f.set_scroll_y(0.0);
                        self.stage.fresh = None;
                    }
                    self.body_with_pull(f, large);
                } else {
                    self.body_still(f, large);
                }
                self.stage.scroll.set(&key, f.scroll_y());
            });
            // the header's hairline shows once content is under it
            let under = if large { fold } else { (scroll / 8.0).clamp(0.0, 1.0) };
            if under > 0.01 {
                f.line(x, body_top - 1.0, x + w, body_top - 1.0, self.k.l.line.alpha(under), 1.0);
            }
            if live {
                // the content fades in over its placeholders when it arrives
                if let Some(t0) = self.stage.arrived {
                    let p = progress(self.now, t0, motion::ARRIVE);
                    if p >= 1.0 {
                        self.stage.arrived = None;
                    } else {
                        f.fill_rect(x, body_top, w, body_h, self.k.l.page.alpha(0.85 * (1.0 - ease_out(p))), 0.0);
                    }
                }
                // a tap on the top of the screen (the status bar) scrolls the page to its top
                if !self.k.blocked && f.hit("##statusbar", x, 0.0, w, lay.top).pressed {
                    self.pending_top = true;
                }
            }
            if chat {
                f.fill_rect(x, lay.body_bottom, w, lay.page_h - lay.body_bottom, self.k.l.elevated, 0.0);
                f.line(x, lay.body_bottom, x + w, lay.body_bottom, self.k.l.line, 1.0);
                self.chat_composer(f, x + lead, lay.body_bottom, col);
            }
        });
    }

    /// The tab bar of the section `current` at `x` (it slides with a page whose conversation has none).
    fn tab_bar_at(&mut self, f: &mut Frame, x: f32, w: f32, h: f32, current: usize) -> Option<usize> {
        let [_, st, _, sb] = self.safe;
        let lay = phone_layout(h, st, sb, self.keyboard, 0.0);
        if lay.tabs_h <= 0.0 {
            return None;
        }
        self.tab_bar(f, x, lay.page_h, w, lay.tabs_h, current)
    }

    /// The page whose title and look the header shows (Delete account is a sheet over Settings).
    fn shown_page(&self) -> Page {
        if self.nav.page() == Page::Delete {
            self.nav.parent().unwrap_or(Page::Main)
        } else {
            self.nav.page()
        }
    }

    /// Go to a place the side menu or the PC's sidebar lists (the side menu closes).
    pub(super) fn go_dest(&mut self, d: Dest) {
        self.drawer.hide(self.now);
        self.menu_search.clear();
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

    /// The swipes from the left edge on a phone: on a page that has Back the page follows the finger, the one under it showing,
    /// and goes back when let go past half way or flicked (else it springs back); on a section's first page it pulls the side
    /// menu out (and a drag on the open menu pushes it back). None while the touch editor fills the page.
    fn gestures(&mut self, f: &mut Frame, w: f32) {
        let (px, _py, down) = self.pointer(f);
        self.prev_down = self.was_down;
        let pressed_now = down && !self.was_down;
        let now = self.now;
        // no edge swipe inside the touch editor: its Scene view owns the fingers (it has its own Back)
        let free = self.phone && self.active_sheet().is_none() && (self.drawer.open || !self.editor_takes_page());
        if free && pressed_now && self.stage.swipe.is_none() && self.stage.drawer_swipe.is_none() {
            if self.drawer.open && !self.drawer.busy(now) {
                self.stage.drawer_swipe = Some((px, Tracker::start(now, px), true));
            } else if !self.drawer.open && px < EDGE {
                if self.nav.can_go_back() {
                    if self.stage.other.is_none() || !self.stage.top_is_current {
                        self.stage.swipe = Some((px, Tracker::start(now, px)));
                    }
                } else {
                    self.stage.drawer_swipe = Some((px, Tracker::start(now, px), false));
                }
            }
        }
        if let Some((sx, mut tr)) = self.stage.swipe {
            tr.push(now, px);
            let t = ((px - sx) / w).clamp(0.0, 1.0);
            if down {
                if !self.stage.slide.held() {
                    // the page under it, as it was left
                    self.stage.other = self.nav.popped();
                    self.stage.top_is_current = true;
                }
                self.stage.slide.hold(t);
                self.stage.swipe = Some((sx, tr));
            } else {
                let v = tr.velocity() / w;
                if self.stage.slide.held() && commits(t, v) {
                    self.stage.release = Some((t, v.max(0.0)));
                    self.stage.slide = Anim::Still(t);
                    self.back();
                    self.haptic(0);
                } else {
                    self.stage.slide.spring_to(0.0, v, now);
                }
                self.stage.swipe = None;
            }
        }
        if let Some((sx, mut tr, from_open)) = self.stage.drawer_swipe {
            let dw = drawer_width(w);
            tr.push(now, px);
            let dx = px - sx;
            if down {
                // it follows the finger once the finger has really moved (a tap on the open menu stays a tap)
                if self.drawer.dragging() || dx.abs() > 8.0 {
                    self.drawer.follow(if from_open { 1.0 + dx.min(0.0) / dw } else { dx / dw });
                }
                self.stage.drawer_swipe = Some((sx, tr, from_open));
            } else {
                if self.drawer.dragging() {
                    let was = self.drawer.open;
                    self.drawer.let_go(tr.velocity() / dw, now);
                    if self.drawer.open != was {
                        self.haptic(0);
                    }
                }
                self.stage.drawer_swipe = None;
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
            Page::Servers | Page::ServerInfo => !self.servers.fresh,
            Page::Forums | Page::ForumSection => !self.forums.fresh,
            Page::ForumThread => !self.forums.posts_fresh,
            _ => false,
        }
    }

    /// A tab tapped again or the top of the screen tapped: the page glides to its top (at once with Reduce motion).
    fn scroll_to_top(&mut self, f: &mut Frame) {
        if self.pending_top {
            self.pending_top = false;
            let y = f.scroll_y();
            if y > 0.5 {
                self.stage.to_top = Some((y, self.now));
            }
        }
        if let Some((from, t0)) = self.stage.to_top {
            let p = if self.reduce_motion { 1.0 } else { progress(self.now, t0, motion::TO_TOP) };
            f.set_scroll_y(from * (1.0 - ease_out(p)));
            if p >= 1.0 {
                self.stage.to_top = None;
            }
        }
    }

    /// The large title at the top of a page's content (it scrolls up under the header, whose small title takes over).
    fn large_title(&mut self, f: &mut Frame) {
        let k = self.k;
        let (x, y) = f.cursor();
        let title = self.page_title(self.shown_page());
        let title = super::style::fit(&title, k.col - 4.0, |t| f.measure(t, text::LARGE_TITLE).0);
        k.strong(f, x + 2.0, y + 2.0, &title, k.l.text, text::LARGE_TITLE);
        f.reserve(k.col, LARGE_H);
    }

    /// The page's body as the other page of a slide draws it: as it was left (its large title, its content), no pull.
    fn body_still(&mut self, f: &mut Frame, large: bool) {
        let (cx, _) = f.cursor();
        self.child_pad = (cx - self.child_at).clamp(0.0, 40.0);
        if large {
            self.large_title(f);
        }
        self.body(f);
    }

    /// The page's body with pull to refresh at its top: a finger dragging the page down at its top (or the pointer pressed at the
    /// top of a page with nothing to scroll) pulls the spinner out with it (a light buzz as it passes the line); let go past the
    /// line, the page refreshes once and the spinner turns until the new data is there. Content that arrives after its
    /// placeholders fades in over them.
    fn body_with_pull(&mut self, f: &mut Frame, large: bool) {
        self.scroll_to_top(f);
        let can_pull = match self.nav.page() {
            Page::Main => !self.editor_takes_page() && (self.nav.section != Section::Profile || self.signed_in()),
            Page::Friends
            | Page::Notifications
            | Page::Messages
            | Page::Servers
            | Page::ServerInfo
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
            let gesture = self.stage.swipe.is_some() || self.stage.drawer_swipe.is_some();
            if down && !self.prev_down && inside && f.scroll_y() <= 0.5 && !gesture {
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
        if self.pull.take_crossed() {
            self.haptic(0);
        }
        let refreshing = self.pull.refreshing();
        if self.pull.take_refresh(now) {
            self.refresh_all();
        }
        let loading = self.page_loading();
        // the data came (not a pull's refresh: that has its spinner): fade it in over the placeholders
        let key = self.nav.key();
        if self.stage.was_loading.as_deref() == Some(key.as_str()) && !loading && !refreshing && !self.pull.busy() && !self.reduce_motion {
            self.stage.arrived = Some(now);
        }
        self.stage.was_loading = if loading { Some(key) } else { None };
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
        if large && self.phone {
            self.large_title(f);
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
        self.servers.players_asked = false;
        self.profile.loaded = None;
        self.profile.message.clear();
        self.updates.refresh(); // the app's versions list and content (updates.rs); a waiting content version shows now
        self.updates.content_apply();
        self.haptic(0);
    }

    /// The page's heading: one compact row (the side menu's button on a section's first page on a phone; Back with the name of
    /// the page it goes back to on a page opened over it), the title, and the page's actions at the right. On a phone the title
    /// is the small one in the middle, shown `fold` (0..1) as far as the large title has scrolled under it; on a PC it is large at
    /// the left. Returns its height.
    fn header(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, fold: f32) -> f32 {
        let k = self.k;
        let row = HEADER_H;
        let cy = y + row * 0.5;
        let shown = self.shown_page();
        let right = x + w - 20.0;
        let actions = self.header_actions_width();
        let small = text::HEADLINE;
        let title = if shown != Page::SignIn { self.page_title(shown) } else { String::new() };
        // the phone's small title, centred in the room the two sides leave
        let tw = if self.phone { f.measure(&title, small).0.min(w * 0.5) } else { 0.0 };
        let mut tx = x;
        if self.nav.can_go_back() && self.nav.page() != Page::Delete {
            let label = if self.phone {
                let room = (w * 0.5 - tw * 0.5 - 40.0 - 8.0).min(130.0);
                let parent = self.nav.parent_title();
                if room >= 44.0 {
                    super::style::fit(parent, room, |t| f.measure(t, text::BODY + 1.0).0)
                } else {
                    String::new()
                }
            } else {
                String::new()
            };
            let lw = if label.is_empty() { 0.0 } else { f.measure(&label, text::BODY + 1.0).0 + 6.0 };
            let hit = k.hit(f, "##back", x - 8.0, y, 44.0 + lw, row);
            let p = k.press("##back", hit.held);
            let c = k.l.accent_text.mix(k.l.accent_text_held, p).alpha(1.0 - 0.35 * p);
            if p > 0.0 && label.is_empty() {
                f.fill_circle(x + 12.0, cy, 20.0, k.l.fill.alpha(p));
            }
            f.icon(Icon::ChevronLeft, x + 12.0, cy, 24.0, c);
            if !label.is_empty() {
                f.draw_text(x + 30.0, cy - (text::BODY + 1.0) * 0.62, &label, c, text::BODY + 1.0);
            }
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
        if !title.is_empty() {
            if self.phone {
                if fold > 0.01 {
                    let t = super::style::fit(&title, w * 0.5, |t| f.measure(t, small).0);
                    let tw = f.measure(&t, small).0;
                    let mut sx = x + (w - tw) * 0.5;
                    // too long for the middle: after the left side instead
                    if sx < tx + 4.0 || sx + tw > right + 20.0 - actions {
                        sx = tx + 4.0;
                    }
                    k.strong(f, sx, cy - small * 0.62 + 4.0 * (1.0 - fold), &t, k.l.text.alpha(fold), small);
                }
            } else {
                // a name (a person's, a section's) can be long: cut to the room left beside the actions at the right
                let size = 28.0;
                let t = super::style::fit(&title, (right + 20.0 - actions) - tx - 8.0, |t| f.measure(t, size).0);
                k.strong(f, tx, cy - size * 0.62, &t, k.l.text, size);
            }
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
        k.strong(f, cx - tw * 0.5, cy - size * 0.62, text, super::style::on_color(k.l.danger), size);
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
            let id = format!("##tab{}", i);
            let hit = k.hit(f, &id, tx, y, tw, TAB_BAR);
            let p = k.press(&id, hit.held);
            let on = i == current;
            let c = if on { k.l.accent_text } else { k.l.dim };
            let mid = tx + tw * 0.5;
            let icon_y = y + 17.0;
            let pill = (tw - 8.0).min(56.0);
            if on || p > 0.0 {
                let fill = if on { k.l.tonal } else { k.l.fill.alpha(p) };
                f.fill_rect(mid - pill * 0.5, icon_y - 13.0, pill, 26.0, fill, radius::PILL);
            }
            // the icon dips a little while pressed and comes back after
            let size = if k.still { 21.0 } else { 21.0 - 2.0 * p };
            f.icon(section_icon(*sec), mid, icon_y, size, c);
            let lw = k.width(f, name, text::CAPTION);
            if on {
                k.strong(f, mid - lw * 0.5, y + 33.0, name, c, text::CAPTION);
            } else {
                f.draw_text(mid - lw * 0.5, y + 33.0, name, c, text::CAPTION);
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
    fn dest_list(&mut self, f: &mut Frame, list: &[Dest], x: f32, y: f32, w: f32, row: f32) -> Option<Dest> {
        let k = self.k;
        let shown = self.nav.current_dest();
        let live = self.menu_live();
        let mut cy = y;
        let mut r = None;
        let whole = list.len() == DESTINATIONS.len();
        for d in list.iter() {
            let id = format!("##dest{}", d.name());
            let hit = if live { f.hit(&id, x, cy, w, row) } else { Default::default() };
            let p = super::motion::press_amount(&id, hit.held, self.now);
            let on = shown == Some(*d);
            if on || p > 0.0 {
                let fill = if on { k.l.tonal.mix(k.l.accent.alpha(0.3), p) } else { k.l.fill.alpha(p) };
                f.fill_rect(x, cy + 2.0, w, row - 4.0, fill, radius::MEDIUM);
            }
            let ic = if on { k.l.accent_text } else { k.l.dim };
            f.icon(dest_icon(*d), x + 24.0, cy + row * 0.5, 21.0, ic);
            let tc = if on { k.l.accent_text } else { k.l.text };
            k.strong(f, x + 48.0, cy + row * 0.5 - text::BODY * 0.62, d.name(), tc, text::BODY);
            if let Some(b) = badge_text(self.dest_count(*d)) {
                self.badge(f, x + w - 22.0, cy + row * 0.5, &b);
            }
            if hit.pressed {
                r = Some(*d);
            }
            cy += row;
            if whole && d.last_section() {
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
        match Some(self.who()).filter(|_| self.is_signed_in()) {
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
                k.strong(f, x + 58.0, cy - 20.0, "Sign in", k.l.accent_text, text::HEADLINE);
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
        let d = self.dest_list(f, &DESTINATIONS, 12.0, 78.0, w - 24.0, row);
        let y = h - 72.0;
        f.line(16.0, y, w - 16.0, y, k.l.line, 1.0);
        if self.account_row(f, 12.0, y + 8.0, w - 24.0, 56.0) {
            self.account_tapped();
        }
        d
    }

    /// The phone's side menu: it slides in from the left over a dim (a tap on the dim, Back or Escape closes it), with who is
    /// signed in at the top, a search box that finds any place by its name or another word for it, and the places under it (the
    /// one shown marked).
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
            // the search box: typing narrows the list to the places that match
            let sy = y + 10.0;
            f.set_cursor(x0 + 12.0, sy);
            f.next_width(dw - 24.0);
            f.input("##menusearch", "Search pages", &mut self.menu_search, false);
            let list = super::nav::search(&self.menu_search.text());
            let ly = f.cursor().1.max(sy + 40.0) + 4.0;
            let room = h - ly - 12.0 - sb.max(8.0) - 9.0;
            let row = (room / DESTINATIONS.len() as f32).clamp(40.0, 50.0);
            if list.is_empty() {
                f.draw_text(x0 + 24.0, ly + 14.0, "No page is called that", l.dim, text::BODY);
            }
            dest = self.dest_list(f, &list, x0 + 12.0, ly, dw - 24.0, row);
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
    /// on a PC) with its grabber, title and close button, then its content. On a phone its top can be dragged down: it follows
    /// the finger, closes when pulled a third of the way or flicked down, else springs back up.
    fn draw_sheet(&mut self, f: &mut Frame, w: f32, h: f32) {
        let Some(sheet) = self.active_sheet() else { return };
        let p_in = ease_out(progress(self.now, self.sheet_t0, motion::SHEET));
        let p = match self.sheet_closing {
            Some(t) => p_in * (1.0 - ease_out(progress(self.now, t, self.stage.sheet_close_len))),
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
        // dragging it down by its top (the grabber, the title row)
        let mut drag = 0.0;
        if self.phone {
            let (px, py, down) = self.pointer(f);
            let now = self.now;
            let top = sy + self.stage.sheet_drag.offset(now);
            let on_top = py >= top && py <= top + head && px < sx + sw - pad - 34.0; // not on the close button
            if down && !self.prev_down && on_top && self.sheet_closing.is_none() && self.stage.sheet_grab.is_none() {
                self.stage.sheet_grab = Some((py - self.stage.sheet_drag.offset(now), Tracker::start(now, py)));
            }
            if let Some((start, mut tr)) = self.stage.sheet_grab {
                tr.push(now, py);
                if down {
                    self.stage.sheet_drag.follow(py - start);
                    self.stage.sheet_grab = Some((start, tr));
                } else {
                    self.stage.sheet_grab = None;
                    if let SheetLetGo::Close(secs) = self.stage.sheet_drag.let_go(tr.velocity(), full, now) {
                        self.close_sheet();
                        self.stage.sheet_close_len = secs;
                    }
                }
            }
            drag = self.stage.sheet_drag.offset(now);
        }
        let slide = slide + drag;
        let shade = p * (1.0 - (drag / full.max(1.0)).clamp(0.0, 1.0) * 0.8);
        f.layer("##scrim", 0.0, 0.0, w, h, l.scrim.alpha(shade), |f| {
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
        Sheet::Stickers => "Stickers",
        Sheet::SendLater => "Send later",
        Sheet::Scheduled => "Waiting to be sent",
        Sheet::ChatRow => "Conversation",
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

/// The widest a page's column gets (points): on a tablet the page keeps a column a phone-app reader's eye can follow, in the middle.
pub const MAX_COLUMN: f32 = 640.0;

/// (the column's left edge from the page's, the column's width) for a page `w` wide.
pub fn page_column(w: f32) -> (f32, f32) {
    let col = (w - 2.0 * MARGIN).min(MAX_COLUMN);
    ((w - col) * 0.5, col)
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
    fn the_column_is_capped_and_centred_on_a_wide_screen() {
        // a phone: the whole width less the margins, nothing to centre
        assert_eq!(page_column(390.0), (MARGIN, 390.0 - 2.0 * MARGIN));
        // a tablet: lines of text stay a readable length, the column in the middle
        let (lead, col) = page_column(820.0);
        assert_eq!(col, MAX_COLUMN);
        assert_eq!(lead * 2.0 + col, 820.0);
        // never narrower than the phone's
        assert!(page_column(700.0).1 >= 700.0 - 2.0 * MARGIN || page_column(700.0).1 == MAX_COLUMN);
    }

    #[test]
    fn splitting() {
        assert_eq!(split(358.0, 2), 175.0);
        assert_eq!(split(358.0, 1), 358.0);
    }
}
