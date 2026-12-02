//! The app's two finger gestures that have state of their own, kept pure (no engine, no window) so they are tested as is:
//! pull to refresh ([`Pull`]: the spinner follows the finger with resistance, a pull past [`PULL_TO_REFRESH`] refreshes once on
//! the lift, the spinner stays while the page loads, then slides away) and the side menu ([`Drawer`]: slides in from the left,
//! follows a swipe from the left edge, and closes with a tap on the dim, Back or Escape). Our own rules, written from what phones'
//! lists and side menus visibly do (iOS's refresh control and Android's navigation drawer as people use them); no code from
//! anywhere else.

use super::style::ease_out;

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
}

impl Default for Pull {
    fn default() -> Self {
        Pull { phase: PullPhase::Idle }
    }
}

impl Pull {
    /// This frame's finger: `distance` past the top, still `held`, or `released` this frame (one of the two, or neither when no
    /// finger pulls). Starts nothing by itself: [`Pull::take_refresh`] says when to refresh.
    pub fn feed(&mut self, distance: f32, held: bool, released: bool, now: f64) {
        match self.phase {
            PullPhase::Idle | PullPhase::Pulling(_) | PullPhase::Settling { .. } if held && distance > 0.0 => {
                self.phase = PullPhase::Pulling(distance);
            }
            PullPhase::Pulling(d) if released || !held => {
                // let go: past the line refreshes; no lift (the finger went back up past the top, or the touch was cancelled)
                // never does
                let d = if released { distance.max(d) } else { d };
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

/// How long the side menu takes to slide (seconds).
pub const DRAWER_MOTION: f64 = 0.26;

/// The side menu's width on a screen `w` wide: most of a phone, never more than 320 points.
pub fn drawer_width(w: f32) -> f32 {
    (w * 0.84).min(320.0).round()
}

/// The side menu: shut, opening, open, closing, or following a finger.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Drawer {
    /// It is (or is going) open.
    pub open: bool,
    /// When the last slide started.
    t0: f64,
    /// Where the slide started from (0 shut .. 1 open), so a slide after a drag goes on from where the finger left it.
    from: f32,
    /// A finger is dragging it: how far open (0..1).
    drag: Option<f32>,
}

impl Default for Drawer {
    fn default() -> Self {
        Drawer { open: false, t0: -10.0, from: 0.0, drag: None }
    }
}

impl Drawer {
    /// How far open it is now (0 shut .. 1 open).
    pub fn amount(&self, now: f64) -> f32 {
        if let Some(d) = self.drag {
            return d.clamp(0.0, 1.0);
        }
        let p = ease_out(((now - self.t0) / DRAWER_MOTION).clamp(0.0, 1.0) as f32);
        let to = if self.open { 1.0 } else { 0.0 };
        self.from + (to - self.from) * p
    }
    /// It shows at all (open, or still sliding shut).
    pub fn shown(&self, now: f64) -> bool {
        self.open || self.drag.is_some() || self.amount(now) > 0.001
    }
    pub fn show(&mut self, now: f64) {
        self.slide(true, now);
    }
    pub fn hide(&mut self, now: f64) {
        self.slide(false, now);
    }
    fn slide(&mut self, open: bool, now: f64) {
        self.from = self.amount(now);
        self.drag = None;
        self.open = open;
        self.t0 = now;
    }
    /// A finger drags it to `amount` open (a swipe from the left edge, or dragging the open menu back).
    pub fn follow(&mut self, amount: f32) {
        self.drag = Some(amount.clamp(0.0, 1.0));
    }
    /// The finger let go after moving `dx` points (+ = towards open) in `secs`: it opens when far enough or flicked open, and
    /// shuts otherwise (a flick shut always shuts).
    pub fn let_go(&mut self, dx: f32, secs: f64, now: f64) {
        let at = self.drag.unwrap_or(if self.open { 1.0 } else { 0.0 });
        let speed = if secs > 0.0 { dx as f64 / secs } else { 0.0 };
        let open = if speed >= 600.0 && dx >= 24.0 {
            true
        } else if speed <= -600.0 && dx <= -24.0 {
            false
        } else {
            at >= 0.5
        };
        self.from = at;
        self.drag = None;
        self.open = open;
        self.t0 = now;
    }
    pub fn dragging(&self) -> bool {
        self.drag.is_some()
    }
    /// Still moving (the app keeps drawing frames).
    pub fn busy(&self, now: f64) -> bool {
        self.drag.is_some() || (now - self.t0) < DRAWER_MOTION
    }
}

#[cfg(test)]
mod tests {
    use super::*;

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
        // a swipe from the edge: it follows the finger, then opens past half way
        d.follow(0.3);
        assert!(d.dragging() && d.shown(4.0) && d.amount(4.0) == 0.3);
        d.follow(0.7);
        d.let_go(220.0, 1.0, 4.0);
        assert!(d.open && !d.dragging());
        assert!((d.amount(4.0) - 0.7).abs() < 1e-5); // it goes on from where the finger left it
        assert_eq!(d.amount(4.0 + DRAWER_MOTION), 1.0);
        // a short slow swipe shuts again; a quick flick opens it however short
        let mut e = Drawer::default();
        e.follow(0.2);
        e.let_go(60.0, 1.0, 0.0);
        assert!(!e.open);
        e.follow(0.15);
        e.let_go(50.0, 0.05, 1.0);
        assert!(e.open);
        // dragging the open menu back: a flick shut shuts it
        e.follow(0.8);
        e.let_go(-40.0, 0.03, 2.0);
        assert!(!e.open);
    }
}
