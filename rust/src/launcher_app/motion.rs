//! How things move in the app, kept pure (no engine, no window) so every rule is tested as is: a critically damped spring for
//! anything a finger lets go of ([`Spring`]), one animated value that can be eased, sprung or held by a finger and taken over
//! half way ([`Anim`]), the finger's speed ([`Tracker`]), whether a let-go drag finishes or springs back ([`commits`]), where the
//! two pages of a push, a pop or a back swipe sit ([`slide_frame`]), how far the large title has folded into the header
//! ([`collapse`]), each page's scroll position ([`ScrollMemory`]) and the pressed look of a button or a row that fades after the
//! finger lifts ([`press_amount`]). Every value is worked out from the app's clock (`now`, seconds), never from a frame count, so
//! a motion takes the same time at 30, 60 or 120 frames a second; and every one ends on its exact end value, so a finished
//! motion draws the same picture twice and the host stops drawing (it skips frames whose picture did not change).
//!
//! Our own code, written from the standard equation of a critically damped spring (x'' + 2wx' + w^2 x = 0, whose solution is
//! x(t) = (c1 + c2 t) e^(-wt)) and from what phones' screens visibly do (a page pushed over the one before it, which moves a
//! third as far and dims; a back swipe that follows the finger; a title that folds into the bar as the list scrolls). No code
//! from anywhere else.

use super::style::{ease_out, motion};
use std::cell::RefCell;

/// A value moving to `to` like a weight on a spring with exactly enough damping not to bounce back and forth: fast, then
/// settling, carrying on the speed a finger gave it. `omega` (per second) sets how quick it is (about 6.6 / omega seconds to
/// settle within a hundredth).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Spring {
    pub from: f32,
    pub to: f32,
    /// The speed at the start (units per second, + towards larger values).
    pub v0: f32,
    pub t0: f64,
    pub omega: f32,
}

/// The motions the app starts itself, for [`length`].
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    /// A page pushed in or popped back (a slide).
    Page,
    /// Another section (already a quick fade).
    Section,
    /// A sheet coming up or going away.
    Sheet,
    /// A scroll glide to the top.
    ToTop,
    /// Content fading in over its placeholders.
    Arrive,
}

/// How long a motion takes (seconds): with Reduce motion off, its own time. With it on, a page slide becomes a quick fade, and
/// the others (the sheet, the glide to the top, content arriving) happen at once; a section change was a fade already and stays
/// one. One place for the rule, so a new motion cannot forget the setting.
pub fn length(kind: Kind, reduce: bool) -> f64 {
    match (kind, reduce) {
        (Kind::Page, false) => motion::PUSH,
        (Kind::Page, true) => motion::FADE,
        (Kind::Section, _) => motion::TAB,
        (Kind::Sheet, false) => motion::SHEET,
        (Kind::ToTop, false) => motion::TO_TOP,
        (Kind::Arrive, false) => motion::ARRIVE,
        (Kind::Sheet | Kind::ToTop | Kind::Arrive, true) => 0.0,
    }
}

/// A spring is at rest when it is this close to its end and this slow (in the value's units; a page's 0..1 is 0.4 points of
/// a phone's width).
const REST: f32 = 0.001;
const REST_SPEED: f32 = 0.01;

impl Spring {
    pub fn new(from: f32, to: f32, v0: f32, t0: f64) -> Spring {
        Spring { from, to, v0, t0, omega: motion::SPRING }
    }
    /// Where it is and how fast it moves at `now`.
    pub fn at(&self, now: f64) -> (f32, f32) {
        let t = (now - self.t0).max(0.0) as f32;
        let c1 = self.from - self.to;
        let c2 = self.v0 + self.omega * c1;
        let e = (-self.omega * t).exp();
        let x = self.to + (c1 + c2 * t) * e;
        let v = (c2 - self.omega * (c1 + c2 * t)) * e;
        (x, v)
    }
    pub fn done(&self, now: f64) -> bool {
        let (x, v) = self.at(now);
        (x - self.to).abs() < REST && v.abs() < REST_SPEED
    }
    /// Its value now, exactly its end once at rest.
    pub fn value(&self, now: f64) -> f32 {
        if self.done(now) {
            self.to
        } else {
            self.at(now).0
        }
    }
}

/// One animated value: still, easing out over a fixed time, on a spring, or held by a finger. Any motion can be taken over
/// half way (a new motion starts from where the old one is, so nothing ever jumps).
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Anim {
    Still(f32),
    Ease {
        from: f32,
        to: f32,
        t0: f64,
        len: f64,
    },
    Spring(Spring),
    /// A finger holds it here.
    Held(f32),
}

impl Default for Anim {
    fn default() -> Self {
        Anim::Still(0.0)
    }
}

impl Anim {
    pub fn value(&self, now: f64) -> f32 {
        match *self {
            Anim::Still(v) | Anim::Held(v) => v,
            Anim::Ease { from, to, t0, len } => {
                if len <= 0.0 || now - t0 >= len {
                    to
                } else {
                    from + (to - from) * ease_out(((now - t0) / len).max(0.0) as f32)
                }
            }
            Anim::Spring(s) => s.value(now),
        }
    }
    /// Where it ends (where the finger holds it, for a held value).
    pub fn target(&self) -> f32 {
        match *self {
            Anim::Still(v) | Anim::Held(v) => v,
            Anim::Ease { to, .. } => to,
            Anim::Spring(s) => s.to,
        }
    }
    /// Nothing moves any more (a held value counts as moving: the finger may move it next frame).
    pub fn done(&self, now: f64) -> bool {
        match *self {
            Anim::Still(_) => true,
            Anim::Held(_) => false,
            Anim::Ease { t0, len, .. } => now - t0 >= len,
            Anim::Spring(s) => s.done(now),
        }
    }
    pub fn held(&self) -> bool {
        matches!(self, Anim::Held(_))
    }
    /// Ease from where it is now to `to` over `len` seconds (0: at once).
    pub fn ease_to(&mut self, to: f32, len: f64, now: f64) {
        let from = self.value(now);
        *self = if len <= 0.0 { Anim::Still(to) } else { Anim::Ease { from, to, t0: now, len } };
    }
    /// Spring from where it is now to `to`, starting at speed `v` (units per second).
    pub fn spring_to(&mut self, to: f32, v: f32, now: f64) {
        let from = self.value(now);
        *self = Anim::Spring(Spring::new(from, to, v, now));
    }
    /// A finger holds it at `v`.
    pub fn hold(&mut self, v: f32) {
        *self = Anim::Held(v);
    }
    /// A finished motion becomes still (so `done` stays true and the value is exact).
    pub fn settle(&mut self, now: f64) {
        if !self.held() && self.done(now) {
            *self = Anim::Still(self.target());
        }
    }
}

/// A finger's speed along one axis, from its last positions: the change over about the last tenth of a second (older samples
/// would mix in a pause before a flick; a single frame's change is too jumpy).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Tracker {
    samples: [(f64, f32); 8],
    n: usize,
}

/// The span of time the speed is measured over (seconds).
const TRACK_SPAN: f64 = 0.1;

impl Tracker {
    pub fn start(t: f64, x: f32) -> Tracker {
        let mut k = Tracker::default();
        k.push(t, x);
        k
    }
    pub fn push(&mut self, t: f64, x: f32) {
        if self.n > 0 && t <= self.samples[(self.n - 1) % 8].0 {
            // the same moment again (two calls in one frame): keep the newest position
            self.samples[(self.n - 1) % 8] = (t, x);
            return;
        }
        self.samples[self.n % 8] = (t, x);
        self.n += 1;
    }
    /// Units per second (0 with fewer than two samples).
    pub fn velocity(&self) -> f32 {
        if self.n < 2 {
            return 0.0;
        }
        let last = self.samples[(self.n - 1) % 8];
        let kept = self.n.min(8);
        let mut first = last;
        for i in 1..kept {
            let s = self.samples[(self.n - 1 - i) % 8];
            // the oldest sample inside the span (or, with none inside it, the one just before it)
            if last.0 - s.0 > TRACK_SPAN && i > 1 {
                break;
            }
            first = s;
        }
        let dt = (last.0 - first.0) as f32;
        if dt <= 1e-4 {
            0.0
        } else {
            (last.1 - first.1) / dt
        }
    }
}

/// Where a let-go drag would come to rest if it kept gliding (its position plus its speed for a short time, as a thrown thing
/// slows down): the drag finishes when that is past half way. `pos` and `v` in the motion's 0..1 units (v per second).
pub fn commits(pos: f32, v: f32) -> bool {
    pos + v * motion::PROJECT >= 0.5
}

/// How far the page under a pushed one moves, as a part of the width (it moves a third as far as the page on top, so the two
/// read as layers), and how dark it gets while covered.
pub const PARALLAX: f32 = 0.3;
pub const UNDER_DIM: f32 = 0.22;

/// Where the two pages of a push, a pop or a back swipe sit on a screen `w` wide when the page on top is `t` of the way off to
/// the right (0: it covers the screen, 1: it is gone and the page under it is back in place).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct SlideFrame {
    pub top_x: f32,
    pub under_x: f32,
    /// How dark the page under is (0..UNDER_DIM, the scrim's strength).
    pub dim: f32,
}

pub fn slide_frame(t: f32, w: f32) -> SlideFrame {
    let t = t.clamp(0.0, 1.0);
    SlideFrame { top_x: (w * t).round(), under_x: (-PARALLAX * w * (1.0 - t)).round(), dim: UNDER_DIM * (1.0 - t) }
}

/// How far the large title has folded into the header (0: the large title shows in full, 1: only the header's small title)
/// for a page scrolled `scroll` points: it folds while the large title (`title_h` tall) passes under the header.
pub fn collapse(scroll: f32, title_h: f32) -> f32 {
    if title_h <= 0.0 {
        return 1.0;
    }
    ((scroll - title_h * 0.35) / (title_h * 0.5)).clamp(0.0, 1.0)
}

/// How far each page was scrolled (by its place, nav::Nav::key), so a page shown again (going back, another tab) is where it
/// was left, a page opened again starts at its top, and a page sliding in or out shows the right header. Small: a page is
/// forgotten when it is opened afresh.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct ScrollMemory {
    spots: Vec<(String, f32)>,
}

impl ScrollMemory {
    pub fn get(&self, key: &str) -> f32 {
        self.spots.iter().find(|(k, _)| k == key).map(|(_, y)| *y).unwrap_or(0.0)
    }
    pub fn set(&mut self, key: &str, y: f32) {
        let y = y.max(0.0);
        match self.spots.iter_mut().find(|(k, _)| k == key) {
            Some(s) => s.1 = y,
            None => {
                if self.spots.len() >= 64 {
                    self.spots.remove(0);
                }
                self.spots.push((key.to_string(), y));
            }
        }
    }
    /// The page at `key` and every page opened over it start at their tops next time.
    pub fn forget_from(&mut self, key: &str) {
        let deeper = format!("{}/", key);
        self.spots.retain(|(k, _)| k != key && !k.starts_with(&deeper));
    }
}

/// How long the pressed look takes to come on and to fade after the finger lifts (seconds).
pub const PRESS_IN: f64 = 0.05;
pub const PRESS_OUT: f64 = 0.22;

#[derive(Clone, Copy, Debug, PartialEq)]
struct Press {
    id: u64,
    held: bool,
    since: f64,
    from: f32,
}

thread_local! {
    static PRESSES: RefCell<Vec<Press>> = const { RefCell::new(Vec::new()) };
}

fn press_id(id: &str) -> u64 {
    // FNV-1a (a plain, well-known hash; it only tells the buttons apart)
    id.bytes().fold(0xcbf2_9ce4_8422_2325u64, |h, b| (h ^ b as u64).wrapping_mul(0x0100_0000_01b3))
}

fn press_value(p: &Press, now: f64) -> f32 {
    let dt = (now - p.since).max(0.0);
    if p.held {
        p.from + (1.0 - p.from) * ((dt / PRESS_IN).min(1.0) as f32)
    } else if dt >= PRESS_OUT * p.from as f64 {
        0.0
    } else {
        p.from * (1.0 - (dt / (PRESS_OUT * p.from as f64)) as f32)
    }
}

/// How pressed the button or row `id` looks (0..1): it comes on quickly while `held` and fades out after the finger lifts, so
/// a quick tap still shows. Kept per id between frames (a small table; ids at rest are dropped).
pub fn press_amount(id: &str, held: bool, now: f64) -> f32 {
    let key = press_id(id);
    PRESSES.with(|t| {
        let mut t = t.borrow_mut();
        let i = t.iter().position(|p| p.id == key);
        match i {
            None if !held => 0.0,
            None => {
                t.push(Press { id: key, held: true, since: now, from: 0.0 });
                if t.len() > 48 {
                    t.remove(0);
                }
                0.0
            }
            Some(i) => {
                let p = t[i];
                let v = press_value(&p, now);
                if p.held != held {
                    t[i] = Press { id: key, held, since: now, from: v };
                } else if !held && v <= 0.0 {
                    t.remove(i);
                }
                v
            }
        }
    })
}

#[cfg(test)]
mod tests {
    #[test]
    fn reduce_motion_turns_slides_into_quick_fades_and_the_rest_into_nothing() {
        assert_eq!(length(Kind::Page, false), motion::PUSH);
        assert_eq!(length(Kind::Page, true), motion::FADE);
        assert!(length(Kind::Page, true) < length(Kind::Page, false) / 2.0 + 0.001);
        assert_eq!(length(Kind::Section, false), length(Kind::Section, true)); // a fade already
        for k in [Kind::Sheet, Kind::ToTop, Kind::Arrive] {
            assert!(length(k, false) > 0.0, "{:?}", k);
            assert_eq!(length(k, true), 0.0, "{:?}", k);
        }
        // a zero length is finished at once (progress is 1), so nothing is left half moved
        assert_eq!(super::super::style::progress(5.0, 5.0, length(Kind::ToTop, true)), 1.0);
    }

    use super::*;

    #[test]
    fn a_spring_settles_on_its_end_without_bouncing() {
        let s = Spring::new(0.0, 1.0, 0.0, 10.0);
        assert_eq!(s.value(10.0), 0.0);
        let mut last = 0.0;
        for i in 1..120 {
            let x = s.value(10.0 + i as f64 / 120.0);
            assert!(x >= last - 1e-6, "it only moves towards its end"); // critically damped: no going back
            assert!(x <= 1.0);
            last = x;
        }
        assert!(s.value(10.25) > 0.9); // quick: most of the way in a quarter of a second
        assert!(s.done(11.0) && s.value(11.0) == 1.0); // at rest it is exactly its end
        assert!(!s.done(10.1));
    }

    #[test]
    fn a_spring_carries_the_fingers_speed() {
        let slow = Spring::new(0.4, 1.0, 0.0, 0.0);
        let thrown = Spring::new(0.4, 1.0, 4.0, 0.0);
        assert!(thrown.value(0.05) > slow.value(0.05));
        let (_, v) = thrown.at(0.0);
        assert!((v - 4.0).abs() < 1e-4);
        // thrown back the other way it turns round and still ends at its end
        let back = Spring::new(0.4, 1.0, -3.0, 0.0);
        assert!(back.value(0.01) < 0.4);
        assert_eq!(back.value(2.0), 1.0);
    }

    #[test]
    fn the_same_motion_at_any_frame_rate() {
        // the value at a moment does not depend on how many frames came before it
        let a = Anim::Ease { from: 0.0, to: 1.0, t0: 0.0, len: 0.3 };
        let at_30: Vec<f32> = (0..10).map(|i| a.value(i as f64 / 30.0)).collect();
        let at_120: Vec<f32> = (0..40).step_by(4).map(|i| a.value(i as f64 / 120.0)).collect();
        assert_eq!(at_30, at_120);
    }

    #[test]
    fn anims_take_over_half_way() {
        let mut a = Anim::Still(0.0);
        a.ease_to(1.0, 0.3, 0.0);
        assert!(!a.done(0.1) && a.value(0.15) > 0.5); // eases out: past half way at half time
        let mid = a.value(0.1);
        a.spring_to(0.0, 0.0, 0.1); // turned round: starts from where it was
        assert!((a.value(0.1) - mid).abs() < 1e-6);
        a.hold(0.42);
        assert!(a.held() && !a.done(5.0) && a.value(5.0) == 0.42);
        a.spring_to(1.0, 2.0, 5.0);
        assert!((a.value(5.0) - 0.42).abs() < 1e-6);
        a.settle(5.05);
        assert!(!matches!(a, Anim::Still(_))); // still moving: unchanged
        a.settle(7.0);
        assert_eq!(a, Anim::Still(1.0));
        a.ease_to(0.0, 0.0, 7.0); // no time: at once
        assert_eq!(a, Anim::Still(0.0));
        assert_eq!(Anim::Ease { from: 0.0, to: 1.0, t0: 0.0, len: 0.3 }.value(0.3), 1.0);
    }

    #[test]
    fn finger_speed() {
        let mut k = Tracker::start(0.0, 0.0);
        assert_eq!(k.velocity(), 0.0);
        for i in 1..=6 {
            k.push(i as f64 / 60.0, i as f32 * 10.0); // 10 points a frame at 60 frames a second
        }
        assert!((k.velocity() - 600.0).abs() < 1.0);
        // a pause then a flick: only the flick counts
        let mut p = Tracker::start(0.0, 0.0);
        p.push(0.5, 0.0);
        p.push(0.55, 0.0);
        p.push(0.6, 40.0);
        p.push(0.62, 60.0);
        assert!(p.velocity() > 500.0);
        // the same moment twice keeps the newer position
        let mut s = Tracker::start(0.0, 0.0);
        s.push(0.1, 10.0);
        s.push(0.1, 20.0);
        assert!((s.velocity() - 200.0).abs() < 1e-3);
        // many samples wrap round the small table
        let mut m = Tracker::start(0.0, 0.0);
        for i in 1..40 {
            m.push(i as f64 * 0.01, i as f32);
        }
        assert!((m.velocity() - 100.0).abs() < 1.0);
    }

    #[test]
    fn a_drag_finishes_past_half_way_or_with_a_flick() {
        assert!(commits(0.6, 0.0));
        assert!(!commits(0.3, 0.0));
        assert!(commits(0.2, 2.5)); // short but flicked
        assert!(!commits(0.7, -3.0)); // far but flicked back
    }

    #[test]
    fn pages_slide_as_layers() {
        let w = 390.0;
        let shown = slide_frame(0.0, w);
        assert_eq!((shown.top_x, shown.under_x), (0.0, -117.0)); // the page under sits a third of the way out, dimmed
        assert!((shown.dim - UNDER_DIM).abs() < 1e-6);
        let gone = slide_frame(1.0, w);
        assert_eq!((gone.top_x, gone.under_x, gone.dim), (390.0, 0.0, 0.0));
        let half = slide_frame(0.5, w);
        assert_eq!((half.top_x, half.under_x), (195.0, -59.0));
        assert_eq!(slide_frame(1.5, w), gone); // a spring's overshoot never shows a gap
    }

    #[test]
    fn large_titles_fold_as_the_page_scrolls() {
        assert_eq!(collapse(0.0, 44.0), 0.0);
        assert_eq!(collapse(10.0, 44.0), 0.0);
        assert!(collapse(30.0, 44.0) > 0.3 && collapse(30.0, 44.0) < 1.0);
        assert_eq!(collapse(60.0, 44.0), 1.0);
        assert_eq!(collapse(0.0, 0.0), 1.0); // no large title: the small one always shows
    }

    #[test]
    fn scroll_positions_are_kept_per_page() {
        let mut m = ScrollMemory::default();
        assert_eq!(m.get("home"), 0.0);
        m.set("home", 300.0);
        m.set("profile/settings", 120.0);
        m.set("profile/settings/about", 40.0);
        m.set("home", 320.0);
        assert_eq!((m.get("home"), m.get("profile/settings")), (320.0, 120.0));
        m.forget_from("profile/settings");
        assert_eq!((m.get("profile/settings"), m.get("profile/settings/about"), m.get("home")), (0.0, 0.0, 320.0));
        m.set("profile/settingsx", 5.0);
        m.forget_from("profile/settings");
        assert_eq!(m.get("profile/settingsx"), 5.0); // only that page and those over it
        m.set("x", -4.0);
        assert_eq!(m.get("x"), 0.0);
        for i in 0..100 {
            m.set(&format!("p{}", i), 1.0);
        }
        assert!(m.spots.len() <= 64);
    }

    #[test]
    fn pressed_looks_fade_after_the_finger_lifts() {
        let id = "##test-press";
        assert_eq!(press_amount(id, false, 0.0), 0.0);
        assert_eq!(press_amount(id, true, 1.0), 0.0); // the frame it goes down
        assert!(press_amount(id, true, 1.0 + PRESS_IN * 0.5) > 0.4);
        assert_eq!(press_amount(id, true, 1.2), 1.0);
        let v = press_amount(id, false, 1.3); // lifted: fades from fully pressed
        assert_eq!(v, 1.0);
        let half = press_amount(id, false, 1.3 + PRESS_OUT * 0.5);
        assert!(half > 0.3 && half < 0.7);
        assert_eq!(press_amount(id, false, 1.3 + PRESS_OUT + 0.01), 0.0);
        assert_eq!(press_amount(id, false, 2.0), 0.0);
        // a quick tap (down one frame, up the next) still shows, briefly
        press_amount("##tap", true, 3.0);
        let a = press_amount("##tap", false, 3.016);
        assert!(a > 0.0);
        assert!(press_amount("##tap", false, 3.016 + PRESS_OUT) == 0.0);
    }
}
