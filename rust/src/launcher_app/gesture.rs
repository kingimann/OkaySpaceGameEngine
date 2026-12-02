//! The app's two finger gestures that have state of their own, kept pure (no engine, no window) so they are tested as is:
//! pull to refresh ([`Pull`]: the spinner follows the finger with resistance, a pull past [`PULL_TO_REFRESH`] refreshes once on
//! the lift, the spinner stays while the page loads, then slides away), the side menu ([`Drawer`]: slides in from the left,
//! follows a swipe from the left edge both ways, springs on with the finger's speed when let go, and closes with a tap on the
//! dim, Back or Escape) and a sheet dragged down by its top ([`SheetDrag`]: follows the finger, closes when pulled far enough or
//! flicked, else springs back up). Our own rules, written from what phones' lists, side menus and sheets visibly do (iOS's
//! refresh control and sheets, Android's navigation drawer as people use them); no code from anywhere else.

use super::motion::{commits, Anim};
use super::style::{ease_out, motion};

/// How far (points) the finger must pull before letting go refreshes.
pub const PULL_TO_REFRESH: f32 = 72.0;
/// The gap the spinner sits in while the page refreshes.
pub const REFRESH_GAP: f32 = 52.0;
/// The spinner shows at least this long (seconds), so a quick refresh still reads as one.
pub const MIN_SPIN: f64 = 0.6;
/// How long the gap takes to close after a refresh or a pull let go too early (seconds).
pub const SETTLE: f64 = 0.25;
/// The furthest the content moves down however far the finger goes (the resistance's limit).
const PULL_LIMIT: f32 = 150.0;

/// How far the content moves for a finger `d` points down: one for one at first, then less and less (it never passes
/// [`PULL_LIMIT`]), so the pull feels like stretching something.
pub fn resist(d: f32) -> f32 {
    let d = d.max(0.0);
    d / (1.0 + d / PULL_LIMIT)
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum PullPhase {
    Idle,
    /// The finger is down, `d` points past the top.
    Pulling(f32),
    /// Let go past the line: the page refreshes. `started`: the refresh was asked for (the frame after the spinner first showed).
    Refreshing {
        since: f64,
        started: bool,
    },
    /// The gap closes from `from` points.
    Settling {
        since: f64,
        from: f32,
    },
}

/// Pull to refresh.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Pull {
    phase: PullPhase,
    /// The finger is past the line this pull (it was crossed: one buzz), and the crossing is still to be reported.
    past: bool,
    crossed: bool,
}

impl Default for Pull {
    fn default() -> Self {
        Pull { phase: PullPhase::Idle, past: false, crossed: false }
    }
}

impl Pull {
    /// This frame's finger: `distance` past the top, still `held`, or `released` this frame (one of the two, or neither when no
    /// finger pulls). Starts nothing by itself: [`Pull::take_refresh`] says when to refresh.
    pub fn feed(&mut self, distance: f32, held: bool, released: bool, now: f64) {
        match self.phase {
            PullPhase::Idle | PullPhase::Pulling(_) | PullPhase::Settling { .. } if held && distance > 0.0 => {
                self.phase = PullPhase::Pulling(distance);
                let past = distance >= PULL_TO_REFRESH;
                if past && !self.past {
                    self.crossed = true;
                }
                self.past = past;
            }
            PullPhase::Pulling(d) if released || !held => {
                // let go: past the line refreshes; no lift (the finger went back up past the top, or the touch was cancelled)
                // never does
                let d = if released { distance.max(d) } else { d };
                self.past = false;
                self.phase = if released && d >= PULL_TO_REFRESH {
                    PullPhase::Refreshing { since: now, started: false }
                } else {
                    PullPhase::Settling { since: now, from: resist(d) }
                };
            }
            PullPhase::Settling { since, .. } if now - since >= SETTLE => self.phase = PullPhase::Idle,
            _ => {}
        }
    }
    /// True once each time the finger pulls past the line (a light buzz says letting go now refreshes).
    pub fn take_crossed(&mut self) -> bool {
        std::mem::take(&mut self.crossed)
    }
    /// True once, on the frame after the spinner first showed at rest: the page should refresh now.
    pub fn take_refresh(&mut self, now: f64) -> bool {
        if let PullPhase::Refreshing { since, started: false } = self.phase {
            if now > since {
                self.phase = PullPhase::Refreshing { since, started: true };
                return true;
            }
        }
        false
    }
    /// The page has its new data (`loading` false): after [`MIN_SPIN`] the spinner goes.
    pub fn loaded(&mut self, loading: bool, now: f64) {
        if let PullPhase::Refreshing { since, started: true } = self.phase {
            if !loading && now - since >= MIN_SPIN {
                self.phase = PullPhase::Settling { since: now, from: REFRESH_GAP };
            }
        }
    }
    /// How far the page's content is moved down now (the spinner sits in this gap).
    pub fn gap(&self, now: f64) -> f32 {
        match self.phase {
            PullPhase::Idle => 0.0,
            PullPhase::Pulling(d) => resist(d),
            PullPhase::Refreshing { .. } => REFRESH_GAP,
            PullPhase::Settling { since, from } => from * (1.0 - ease_out(((now - since) / SETTLE) as f32)),
        }
    }
    /// How far to the line the finger is (0..1) while pulling; 1 while refreshing (the spinner's marks all show).
    pub fn reach(&self) -> f32 {
        match self.phase {
            PullPhase::Pulling(d) => (d / PULL_TO_REFRESH).min(1.0),
            PullPhase::Refreshing { .. } => 1.0,
            _ => 0.0,
        }
    }
    pub fn pulling(&self) -> bool {
        matches!(self.phase, PullPhase::Pulling(_))
    }
    /// The spinner turns: a refresh is under way.
    pub fn refreshing(&self) -> bool {
        matches!(self.phase, PullPhase::Refreshing { .. })
    }
    /// Something is still moving (the app keeps drawing frames).
    pub fn busy(&self) -> bool {
        self.phase != PullPhase::Idle
    }
}

/// The pointer form of a pull (a mouse, or a finger on a page with nothing to scroll): pressed at the top of the page at `start`
/// and now at `y`, down or let go. Gives (distance, held, released) as the finger form gives them.
pub fn pointer_pull(start: Option<f32>, y: f32, down: bool) -> (f32, bool, bool) {
    match start {
        Some(s) => {
            let d = (y - s).max(0.0);
            if down {
                (d, d > 0.0, false)
            } else {
                (d, false, d > 0.0)
            }
        }
        None => (0.0, false, false),
    }
}

// ---- the side menu ---------------------------------------------------------------------------------------------------------

/// How long the side menu takes to slide when tapped open or shut (seconds).
pub const DRAWER_MOTION: f64 = 0.28;

/// The side menu's width on a screen `w` wide: most of a phone, never more than 320 points.
pub fn drawer_width(w: f32) -> f32 {
    (w * 0.84).min(320.0).round()
}

/// The side menu: how far open it is (0 shut .. 1 open), sliding, springing or held by a finger.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Drawer {
    /// It is (or is going) open.
    pub open: bool,
    at: Anim,
    /// Slides happen at once (Reduce motion).
    pub still: bool,
}

impl Default for Drawer {
    fn default() -> Self {
        Drawer { open: false, at: Anim::Still(0.0), still: false }
    }
}

impl Drawer {
    /// How far open it is now (0 shut .. 1 open).
    pub fn amount(&self, now: f64) -> f32 {
        self.at.value(now).clamp(0.0, 1.0)
    }
    /// It shows at all (open, or still sliding shut).
    pub fn shown(&self, now: f64) -> bool {
        self.open || self.at.held() || self.amount(now) > 0.001
    }
    pub fn show(&mut self, now: f64) {
        self.slide(true, now);
    }
    pub fn hide(&mut self, now: f64) {
        self.slide(false, now);
    }
    fn slide(&mut self, open: bool, now: f64) {
        self.open = open;
        let to = if open { 1.0 } else { 0.0 };
        self.at.ease_to(to, if self.still { 0.0 } else { DRAWER_MOTION }, now);
    }
    /// A finger drags it to `amount` open (a swipe from the left edge, or dragging the open menu back).
    pub fn follow(&mut self, amount: f32) {
        self.at.hold(amount.clamp(0.0, 1.0));
    }
    /// The finger let go moving at `v` (menu widths per second, + towards open): it springs open when far enough or flicked
    /// open, and shut otherwise (a flick shut always shuts), carrying the finger's speed.
    pub fn let_go(&mut self, v: f32, now: f64) {
        let at = self.amount(now);
        self.open = commits(at, v);
        let to = if self.open { 1.0 } else { 0.0 };
        if self.still {
            self.at = Anim::Still(to);
        } else {
            self.at.spring_to(to, v, now);
        }
    }
    pub fn dragging(&self) -> bool {
        self.at.held()
    }
    /// Still moving (the app keeps drawing frames).
    pub fn busy(&self, now: f64) -> bool {
        !self.at.done(now)
    }
}

/// A sheet dragged down by its top: how far down (points) it is moved from where it sits.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct SheetDrag {
    at: Anim,
}

/// What letting go of a dragged sheet does.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum SheetLetGo {
    /// It closes, sliding the rest of the way down in this many seconds (quicker the faster it was flicked).
    Close(f64),
    /// It springs back up.
    Stay,
}

impl SheetDrag {
    /// The finger is `dy` points below where it pressed: the sheet follows it down; pulled up it moves only a little (it is
    /// as high as it goes).
    pub fn follow(&mut self, dy: f32) {
        let d = if dy >= 0.0 { dy } else { -resist(-dy) * 0.25 };
        self.at.hold(d);
    }
    /// How far down it is moved now.
    pub fn offset(&self, now: f64) -> f32 {
        self.at.value(now)
    }
    pub fn dragging(&self) -> bool {
        self.at.held()
    }
    pub fn busy(&self, now: f64) -> bool {
        !self.at.done(now)
    }
    /// The finger let go moving down at `v` points a second on a sheet `full` points tall: past a third of its height (or
    /// flicked down) it closes, else it springs back.
    pub fn let_go(&mut self, v: f32, full: f32, now: f64) -> SheetLetGo {
        let full = full.max(1.0);
        let d = self.offset(now);
        // projected like any let-go drag, with the line a third of the way down (a sheet closes more easily than a page goes back)
        if commits(d / full + 1.0 / 6.0, v / full) && d > 0.0 {
            self.at = Anim::Still(d); // held where it is: the closing slide takes it on from here
            let left = (full - d).max(0.0);
            let secs = if v > 1.0 { (left / v) as f64 } else { motion::SHEET * 0.8 };
            SheetLetGo::Close(secs.clamp(0.12, motion::SHEET * 0.8))
        } else {
            self.at.spring_to(0.0, v, now);
            SheetLetGo::Stay
        }
    }
    /// Back to rest (a sheet opened afresh).
    pub fn reset(&mut self) {
        self.at = Anim::Still(0.0);
    }
}

/// How long a finger rests on something before it counts as a long press (seconds).
pub const LONG_PRESS_SECS: f64 = 0.5;
/// How far (points) the finger, or the page under it, may move during a long press before it is a scroll instead.
pub const LONG_PRESS_SLOP: f32 = 8.0;

#[derive(Clone, Copy, Debug, PartialEq)]
struct Rest {
    id: i64,
    t0: f64,
    x0: f32,
    y0: f32,
    scroll0: f32,
    /// The press already did its job (the long press fired) or turned into a scroll: letting go must not tap too.
    used: bool,
}

/// A press held on one thing (a message, a row; `id` tells which) without moving: [`LongPress::step`] says once, when
/// [`LONG_PRESS_SECS`] have passed. Moving the finger more than [`LONG_PRESS_SLOP`], or the page scrolling that far under it,
/// cancels it (that press was a scroll), and a press that fired or was cancelled is "used" so the tap on letting go is not
/// also taken. Kept pure (times and positions come in) so it is tested as is; shared by every list that wants a long press.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct LongPress {
    rest: Option<Rest>,
}

impl LongPress {
    /// Call each frame for each thing that can be held, with `down` true while the finger is on it. `fresh` is true on the
    /// frame the finger went down. `at` is the finger's x and y and the page's scroll, `now` the clock (seconds).
    /// True once, on the frame the hold is long enough.
    pub fn step(&mut self, id: i64, down: bool, fresh: bool, at: (f32, f32, f32), now: f64) -> bool {
        let (x, y, scroll_y) = at;
        if !down {
            return false;
        }
        match self.rest {
            Some(r) if r.id == id && !fresh => {
                if r.used {
                    return false;
                }
                if (x - r.x0).abs() > LONG_PRESS_SLOP || (y - r.y0).abs() > LONG_PRESS_SLOP || (scroll_y - r.scroll0).abs() > LONG_PRESS_SLOP {
                    self.rest = Some(Rest { used: true, ..r }); // a scroll, not a hold
                    return false;
                }
                if now - r.t0 >= LONG_PRESS_SECS {
                    self.rest = Some(Rest { used: true, ..r });
                    return true;
                }
                false
            }
            _ => {
                self.rest = Some(Rest { id, t0: now, x0: x, y0: y, scroll0: scroll_y, used: false });
                false
            }
        }
    }
    /// The press on `id` fired or was cancelled by a scroll: a tap on letting go would be a mistake.
    pub fn used(&self, id: i64) -> bool {
        self.rest.is_some_and(|r| r.id == id && r.used)
    }
    /// Forget any press (a page was left).
    pub fn clear(&mut self) {
        self.rest = None;
    }
}

/// How far (points) a bubble must be dragged sideways before letting go starts a reply.
pub const SWIPE_REPLY_PT: f32 = 60.0;
/// How far the finger moves before the press is told apart as a sideways drag or a scroll (points).
pub const SWIPE_SLOP: f32 = 10.0;
/// The most a bubble is drawn aside (points); a finger further than that does not drag it further.
pub const SWIPE_MAX: f32 = 84.0;

#[derive(Clone, Copy, Debug, PartialEq)]
enum Axis {
    /// Not moved far enough yet.
    Undecided,
    /// Mostly sideways to the right: a swipe to reply.
    Across,
    /// Mostly up or down (or the page scrolled, or the wrong way): the page's scroll, never a swipe for this press.
    Scroll,
}

#[derive(Clone, Copy, Debug, PartialEq)]
struct Drag {
    id: i64,
    x0: f32,
    y0: f32,
    scroll0: f32,
    axis: Axis,
    dx: f32,
    /// The finger let go (the reply, if any, was told).
    done: bool,
}

/// A bubble dragged to the right to answer it. Kept pure (positions come in) so it is tested as is. The rule: the press
/// is a swipe only when the first movement past [`SWIPE_SLOP`] is mostly sideways (more than twice as far across as up or
/// down), to the right, and the page has not scrolled; from then on the bubble follows the finger (up to [`SWIPE_MAX`]) and
/// letting go past [`SWIPE_REPLY_PT`] starts the reply. Anything else is left to scrolling and to the long press, so
/// vertical scrolling always wins. One direction for every message (right), as the phone messaging apps do.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct SwipeReply {
    drag: Option<Drag>,
}

impl SwipeReply {
    /// Call each frame for each bubble, with `down` true while the finger that went down on it is still down. `fresh` is true
    /// on the frame the finger went down; `at` is the finger's x and y and the page's scroll. True once, on the frame the
    /// finger lets go of `id` far enough across.
    pub fn step(&mut self, id: i64, down: bool, fresh: bool, at: (f32, f32, f32)) -> bool {
        let (x, y, scroll_y) = at;
        if down {
            match self.drag {
                Some(d) if d.id == id && !fresh => {
                    let mut d = d;
                    if d.axis == Axis::Undecided {
                        let (ax, ay) = (x - d.x0, (y - d.y0).abs());
                        if ax.abs().max(ay) > SWIPE_SLOP || (scroll_y - d.scroll0).abs() > SWIPE_SLOP {
                            let scrolled = (scroll_y - d.scroll0).abs() > LONG_PRESS_SLOP;
                            d.axis = if !scrolled && ax > 0.0 && ax > 2.0 * ay { Axis::Across } else { Axis::Scroll };
                        }
                    }
                    if d.axis == Axis::Across {
                        d.dx = (x - d.x0).max(0.0);
                    }
                    self.drag = Some(d);
                }
                _ => {
                    self.drag = Some(Drag { id, x0: x, y0: y, scroll0: scroll_y, axis: Axis::Undecided, dx: 0.0, done: false });
                }
            }
            return false;
        }
        match self.drag {
            Some(mut d) if d.id == id && d.axis == Axis::Across => {
                let go = d.dx >= SWIPE_REPLY_PT && !d.done;
                d.dx = 0.0;
                d.done = true;
                self.drag = Some(d);
                go
            }
            _ => false,
        }
    }
    /// How far the bubble is drawn aside now (0 when it is not being dragged).
    pub fn shift(&self, id: i64) -> f32 {
        match self.drag {
            Some(d) if d.id == id && d.axis == Axis::Across => d.dx.clamp(0.0, SWIPE_MAX),
            _ => 0.0,
        }
    }
    /// 0 to 1: how close the drag is to the line that starts a reply (the arrow's strength).
    pub fn reach(&self, id: i64) -> f32 {
        match self.drag {
            Some(d) if d.id == id && d.axis == Axis::Across => (d.dx / SWIPE_REPLY_PT).clamp(0.0, 1.0),
            _ => 0.0,
        }
    }
    /// A press that started on `id` is still being followed (not let go yet): the caller then keeps telling it "down" while the
    /// finger is down anywhere, since a finger dragged sideways soon leaves the bubble it started on.
    pub fn tracking(&self, id: i64) -> bool {
        self.drag.is_some_and(|d| d.id == id && !d.done)
    }
    /// The press on `id` is (or was) a swipe: letting go must not tap the bubble too.
    pub fn used(&self, id: i64) -> bool {
        self.drag.is_some_and(|d| d.id == id && d.axis == Axis::Across)
    }
    /// Forget any drag (a page was left).
    pub fn clear(&mut self) {
        self.drag = None;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_sideways_drag_past_the_line_replies_on_letting_go() {
        let mut s = SwipeReply::default();
        assert!(!s.step(5, true, true, (100.0, 300.0, 0.0)));
        assert!(!s.step(5, true, false, (130.0, 303.0, 0.0)));
        assert!(s.used(5) && !s.used(6));
        assert!((s.shift(5) - 30.0).abs() < 1e-3 && (s.reach(5) - 0.5).abs() < 1e-3);
        assert!(!s.step(5, true, false, (170.0, 305.0, 0.0)));
        assert_eq!(s.reach(5), 1.0);
        assert!(s.step(5, false, false, (170.0, 305.0, 0.0))); // let go: reply, once
        assert!(!s.step(5, false, false, (170.0, 305.0, 0.0)));
        assert_eq!(s.shift(5), 0.0); // the bubble springs back
        assert!(s.used(5)); // the tap on letting go is not taken
    }

    #[test]
    fn a_press_is_followed_until_the_finger_lets_go() {
        let mut s = SwipeReply::default();
        assert!(!s.tracking(1));
        s.step(1, true, true, (10.0, 10.0, 0.0));
        assert!(s.tracking(1) && !s.tracking(2));
        s.step(1, true, false, (90.0, 12.0, 0.0));
        assert!(s.tracking(1));
        assert!(s.step(1, false, false, (90.0, 12.0, 0.0)));
        assert!(!s.tracking(1)); // let go
    }

    #[test]
    fn a_short_drag_does_not_reply_but_is_still_not_a_tap() {
        let mut s = SwipeReply::default();
        s.step(1, true, true, (100.0, 100.0, 0.0));
        s.step(1, true, false, (140.0, 100.0, 0.0));
        assert!(!s.step(1, false, false, (140.0, 100.0, 0.0)));
        assert!(s.used(1));
    }

    #[test]
    fn mostly_vertical_movement_is_a_scroll_and_never_a_swipe() {
        let mut s = SwipeReply::default();
        s.step(2, true, true, (100.0, 300.0, 0.0));
        s.step(2, true, false, (112.0, 330.0, 0.0)); // down 30, across 12: a scroll
        // even if the finger then wanders far across, this press stays a scroll
        s.step(2, true, false, (260.0, 335.0, 0.0));
        assert!(!s.used(2) && s.shift(2) == 0.0 && s.reach(2) == 0.0);
        assert!(!s.step(2, false, false, (260.0, 335.0, 0.0)));
    }

    #[test]
    fn a_page_that_scrolled_under_the_finger_is_a_scroll() {
        let mut s = SwipeReply::default();
        s.step(3, true, true, (100.0, 300.0, 400.0));
        s.step(3, true, false, (150.0, 300.0, 440.0));
        assert!(!s.used(3) && s.shift(3) == 0.0);
        assert!(!s.step(3, false, false, (150.0, 300.0, 440.0)));
    }

    #[test]
    fn dragging_left_does_nothing() {
        let mut s = SwipeReply::default();
        s.step(4, true, true, (200.0, 300.0, 0.0));
        s.step(4, true, false, (100.0, 300.0, 0.0));
        assert!(!s.used(4) && s.shift(4) == 0.0);
        assert!(!s.step(4, false, false, (100.0, 300.0, 0.0)));
    }

    #[test]
    fn the_bubble_stops_following_at_the_most_and_a_back_drag_cancels() {
        let mut s = SwipeReply::default();
        s.step(6, true, true, (0.0, 0.0, 0.0));
        s.step(6, true, false, (300.0, 0.0, 0.0));
        assert_eq!(s.shift(6), SWIPE_MAX);
        // the finger comes back under the line before letting go: no reply
        s.step(6, true, false, (20.0, 0.0, 0.0));
        assert!(!s.step(6, false, false, (20.0, 0.0, 0.0)));
    }

    #[test]
    fn a_new_press_or_another_bubble_starts_over() {
        let mut s = SwipeReply::default();
        s.step(7, true, true, (0.0, 0.0, 0.0));
        s.step(7, true, false, (80.0, 0.0, 0.0));
        assert!(s.step(7, false, false, (80.0, 0.0, 0.0)));
        s.step(7, true, true, (0.0, 0.0, 0.0)); // pressed again
        assert!(!s.used(7) && s.shift(7) == 0.0);
        s.step(8, true, true, (0.0, 0.0, 0.0)); // another bubble
        assert!(!s.used(7));
        s.clear();
        assert!(!s.used(8));
    }

    #[test]
    fn a_swipe_and_a_long_press_do_not_both_fire() {
        // the long press cancels itself when the finger moves across, and a still finger never swipes
        let mut lp = LongPress::default();
        let mut s = SwipeReply::default();
        lp.step(9, true, true, (50.0, 50.0, 0.0), 0.0);
        s.step(9, true, true, (50.0, 50.0, 0.0));
        lp.step(9, true, false, (110.0, 52.0, 0.0), 0.2);
        s.step(9, true, false, (110.0, 52.0, 0.0));
        assert!(lp.used(9) && s.used(9));
        assert!(!lp.step(9, true, false, (110.0, 52.0, 0.0), 1.0)); // never fires later
        let mut still = SwipeReply::default();
        still.step(9, true, true, (50.0, 50.0, 0.0));
        still.step(9, true, false, (52.0, 51.0, 0.0));
        assert!(!still.step(9, false, false, (52.0, 51.0, 0.0)) && !still.used(9));
    }

    #[test]
    fn long_press_fires_once_after_half_a_second() {
        let mut lp = LongPress::default();
        assert!(!lp.step(7, true, true, (50.0, 50.0, 0.0), 10.0)); // the finger goes down
        assert!(!lp.step(7, true, false, (50.0, 50.0, 0.0), 10.3)); // not yet
        assert!(!lp.used(7));
        assert!(lp.step(7, true, false, (52.0, 51.0, 0.0), 10.5)); // a little shake is fine: it fires
        assert!(lp.used(7));
        assert!(!lp.step(7, true, false, (52.0, 51.0, 0.0), 11.0)); // only once
        assert!(lp.used(7) && !lp.used(8)); // letting go is not a tap
    }

    #[test]
    fn long_press_is_cancelled_by_moving_or_scrolling() {
        let mut lp = LongPress::default();
        lp.step(1, true, true, (50.0, 50.0, 0.0), 0.0);
        assert!(!lp.step(1, true, false, (50.0, 70.0, 0.0), 0.2)); // dragged: a scroll
        assert!(lp.used(1));
        assert!(!lp.step(1, true, false, (50.0, 50.0, 0.0), 2.0)); // and it never fires later
        // the page scrolling under a still finger cancels it too
        let mut lp = LongPress::default();
        lp.step(2, true, true, (50.0, 50.0, 100.0), 0.0);
        assert!(!lp.step(2, true, false, (50.0, 50.0, 130.0), 0.3));
        assert!(!lp.step(2, true, false, (50.0, 50.0, 130.0), 0.9) && lp.used(2));
    }

    #[test]
    fn long_press_restarts_for_a_new_press_or_another_thing() {
        let mut lp = LongPress::default();
        lp.step(1, true, true, (0.0, 0.0, 0.0), 0.0);
        assert!(lp.step(1, true, false, (0.0, 0.0, 0.0), 0.6));
        assert!(!lp.step(1, true, true, (0.0, 0.0, 0.0), 1.0)); // a new press on the same thing starts over
        assert!(!lp.used(1));
        assert!(!lp.step(1, true, false, (0.0, 0.0, 0.0), 1.4));
        assert!(lp.step(1, true, false, (0.0, 0.0, 0.0), 1.5));
        assert!(!lp.step(2, true, false, (0.0, 0.0, 0.0), 9.0)); // another thing under a held finger starts its own count
        assert!(!lp.step(2, false, false, (0.0, 0.0, 0.0), 9.6)); // not down: nothing
        lp.clear();
        assert!(!lp.used(2));
    }

    #[test]
    fn resistance() {
        assert_eq!(resist(0.0), 0.0);
        assert_eq!(resist(-5.0), 0.0);
        assert!((resist(10.0) - 10.0).abs() < 1.0); // about one for one at first
        assert!(resist(72.0) > 40.0 && resist(72.0) < 72.0);
        assert!(resist(1000.0) < PULL_LIMIT); // never past the limit
        assert!(resist(200.0) > resist(100.0)); // always further for a further finger
    }

    #[test]
    fn pull_past_the_line_refreshes_once_and_spins_while_loading() {
        let mut p = Pull::default();
        assert!(!p.busy() && p.gap(0.0) == 0.0);
        p.feed(30.0, true, false, 0.0);
        assert!(p.pulling() && (p.reach() - 30.0 / 72.0).abs() < 1e-5);
        assert!(p.gap(0.0) > 20.0 && p.gap(0.0) < 30.0); // it follows the finger, with resistance
        p.feed(90.0, true, false, 0.1);
        assert_eq!(p.reach(), 1.0);
        p.feed(90.0, false, true, 0.2); // let go past the line
        assert!(p.refreshing() && p.gap(0.2) == REFRESH_GAP);
        assert!(!p.take_refresh(0.2)); // the spinner shows at rest for a frame first
        assert!(p.take_refresh(0.22));
        assert!(!p.take_refresh(0.24)); // once
        p.loaded(false, 0.3); // too soon: it spins at least MIN_SPIN
        assert!(p.refreshing());
        p.loaded(true, 1.0); // still loading
        assert!(p.refreshing());
        p.loaded(false, 1.1);
        assert!(!p.refreshing() && p.busy());
        assert!(p.gap(1.1) > 50.0 && p.gap(1.1 + SETTLE * 0.5) < REFRESH_GAP);
        p.feed(0.0, false, false, 1.1 + SETTLE + 0.01);
        assert!(!p.busy() && p.gap(2.0) == 0.0);
    }

    #[test]
    fn a_short_pull_springs_back_without_refreshing() {
        let mut p = Pull::default();
        p.feed(40.0, true, false, 0.0);
        p.feed(40.0, false, true, 0.1);
        assert!(!p.refreshing() && !p.take_refresh(0.2));
        assert!(p.gap(0.1) > 0.0);
        p.feed(0.0, false, false, 0.1 + SETTLE + 0.01);
        assert!(!p.busy());
        // a touch that ended with no lift (cancelled by the system) never refreshes, however far it had gone
        p.feed(100.0, true, false, 1.0);
        p.feed(0.0, false, false, 1.1);
        assert!(!p.refreshing() && !p.take_refresh(1.2));
    }

    #[test]
    fn a_new_pull_while_spinning_is_ignored() {
        let mut p = Pull::default();
        p.feed(100.0, true, false, 0.0);
        p.feed(100.0, false, true, 0.1);
        assert!(p.take_refresh(0.2));
        p.feed(120.0, true, false, 0.3);
        assert!(p.refreshing()); // no second refresh while one runs
        assert!(!p.take_refresh(0.4));
    }

    #[test]
    fn pointer_pulls() {
        assert_eq!(pointer_pull(None, 300.0, true), (0.0, false, false));
        assert_eq!(pointer_pull(Some(100.0), 180.0, true), (80.0, true, false));
        assert_eq!(pointer_pull(Some(100.0), 180.0, false), (80.0, false, true));
        assert_eq!(pointer_pull(Some(100.0), 60.0, true), (0.0, false, false)); // up is a scroll, not a pull
    }

    #[test]
    fn crossing_the_line_is_told_once() {
        let mut p = Pull::default();
        p.feed(40.0, true, false, 0.0);
        assert!(!p.take_crossed());
        p.feed(80.0, true, false, 0.1);
        assert!(p.take_crossed());
        assert!(!p.take_crossed());
        p.feed(90.0, true, false, 0.2); // still past: no second buzz
        assert!(!p.take_crossed());
        p.feed(50.0, true, false, 0.3); // back above the line, then past it again
        p.feed(75.0, true, false, 0.4);
        assert!(p.take_crossed());
    }

    #[test]
    fn drawer_slides_and_follows_the_finger() {
        assert_eq!(drawer_width(390.0), 320.0);
        assert_eq!(drawer_width(320.0), 269.0);
        let mut d = Drawer::default();
        assert!(!d.shown(0.0) && d.amount(0.0) == 0.0);
        d.show(1.0);
        assert!(d.open && d.shown(1.0) && d.busy(1.1));
        assert!(d.amount(1.0 + DRAWER_MOTION * 0.5) > 0.5); // it eases out
        assert_eq!(d.amount(1.0 + DRAWER_MOTION), 1.0);
        assert!(!d.busy(2.0));
        d.hide(2.0);
        assert!(!d.open && d.shown(2.0));
        assert_eq!(d.amount(2.0 + DRAWER_MOTION), 0.0);
        assert!(!d.shown(3.0));
        // a swipe from the edge: it follows the finger, then springs open past half way
        d.follow(0.3);
        assert!(d.dragging() && d.shown(4.0) && d.amount(4.0) == 0.3);
        d.follow(0.7);
        d.let_go(0.2, 4.0);
        assert!(d.open && !d.dragging());
        assert!((d.amount(4.0) - 0.7).abs() < 1e-5); // it goes on from where the finger left it
        assert!(d.amount(4.1) > 0.7);
        assert_eq!(d.amount(5.0), 1.0);
        assert!(!d.busy(5.0));
        // a short slow swipe shuts again; a quick flick opens it however short
        let mut e = Drawer::default();
        e.follow(0.2);
        e.let_go(0.3, 0.0);
        assert!(!e.open);
        e.follow(0.15);
        e.let_go(3.0, 1.0);
        assert!(e.open);
        // dragging the open menu back: a flick shut shuts it
        e.follow(0.8);
        e.let_go(-3.0, 2.0);
        assert!(!e.open);
        assert_eq!(e.amount(3.0), 0.0);
        // Reduce motion: at once
        let mut s = Drawer { still: true, ..Drawer::default() };
        s.show(0.0);
        assert_eq!(s.amount(0.0), 1.0);
        s.follow(0.2);
        s.let_go(0.0, 1.0);
        assert_eq!(s.amount(1.0), 0.0);
    }

    #[test]
    fn a_dragged_sheet_closes_or_springs_back() {
        let mut s = SheetDrag::default();
        assert_eq!(s.offset(0.0), 0.0);
        s.follow(60.0);
        assert!(s.dragging() && s.offset(0.0) == 60.0);
        assert_eq!(s.let_go(0.0, 400.0, 0.0), SheetLetGo::Stay); // a short slow pull springs back
        assert!(s.offset(0.05) < 60.0 && s.busy(0.05));
        assert_eq!(s.offset(1.0), 0.0);
        s.follow(150.0);
        assert!(matches!(s.let_go(0.0, 400.0, 2.0), SheetLetGo::Close(_))); // past a third: closes
        s.reset();
        s.follow(40.0);
        match s.let_go(1500.0, 400.0, 3.0) {
            SheetLetGo::Close(t) => assert!(t < 0.3), // flicked: closes, quickly
            SheetLetGo::Stay => panic!("a flick closes it"),
        }
        s.reset();
        s.follow(-80.0); // pulled up: it gives a little, no more
        assert!(s.offset(0.0) < 0.0 && s.offset(0.0) > -25.0);
        assert_eq!(s.let_go(0.0, 400.0, 4.0), SheetLetGo::Stay);
    }
}
