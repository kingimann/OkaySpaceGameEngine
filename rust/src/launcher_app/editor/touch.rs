//! The Scene view's fingers as camera and handle actions, with no drawing and no engine (so the rules are tested on their own):
//! one finger dragged on empty space turns the camera around what it looks at, one finger on a handle drags the handle, two
//! fingers slide the view together and pinch to zoom, a tap selects, a second tap on the same place frames what was tapped, a
//! finger held still on one place (a long press) selects it and opens its menu.
//! A desktop's stand-ins: the mouse wheel zooms and a right or middle drag slides the view. Written from the usual touch
//! conventions of 3D viewers (a "slop" distance before a press counts as a drag, a double-tap window); our own code.

/// What the view saw this frame (points, in the view's own coordinates).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct TouchInput {
    /// The pointer (the mouse or the first finger), and whether it is down.
    pub x: f32,
    pub y: f32,
    pub down: bool,
    /// The pointer is over the view itself (not over a button drawn on it, not under a sheet).
    pub inside: bool,
    /// The clock (seconds).
    pub now: f64,
    /// Two fingers: their spread now over the last frame's, and the point between them.
    pub pinch: bool,
    pub pinch_delta: f32,
    pub center: (f32, f32),
    /// The mouse wheel, and the right or middle button held.
    pub wheel: f32,
    pub alt_held: bool,
}

/// What to do with the camera or the selection.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Action {
    /// Turn the camera (degrees of yaw, degrees of pitch).
    Orbit(f32, f32),
    /// Slide the view so the scene follows (points).
    Pan(f32, f32),
    /// Closer (> 1) or further (< 1).
    Zoom(f32),
    /// Select what is at the point.
    Tap(f32, f32),
    /// The second of two taps on one place: select it and look at it.
    DoubleTap(f32, f32),
    /// A finger held still on one place: select it and open what can be done with it.
    LongPress(f32, f32),
    /// A handle was grabbed at the point; it follows the finger; the finger lifted (true) or a second finger cancelled it (false).
    DragBegin(f32, f32),
    DragMove(f32, f32),
    DragEnd(bool),
}

/// How far a press may move and still be a tap (points).
pub const SLOP: f32 = 8.0;
/// Degrees the camera turns per point dragged.
pub const ORBIT_DEGREES_PER_POINT: f32 = 0.35;
/// Two taps this close in time (seconds) and space (points) are a double tap.
pub const DOUBLE_TAP_SECONDS: f64 = 0.35;
pub const DOUBLE_TAP_POINTS: f32 = 30.0;
/// A finger held this long (seconds) without moving is a long press.
pub const LONG_PRESS_SECONDS: f64 = 0.5;

#[derive(Clone, Copy, Debug, Default, PartialEq)]
enum State {
    #[default]
    Idle,
    /// Down on empty space, not moved past the slop yet.
    Pending {
        sx: f32,
        sy: f32,
        t: f64,
    },
    Orbiting {
        lx: f32,
        ly: f32,
    },
    Dragging,
    Pinching {
        cx: f32,
        cy: f32,
    },
    /// After a pinch, until the last finger lifts (it does nothing).
    Waiting,
}

/// The view's touch state between frames.
#[derive(Clone, Debug, Default)]
pub struct ViewTouch {
    state: State,
    was_down: bool,
    last_tap: Option<(f32, f32, f64)>,
    alt_last: Option<(f32, f32)>,
}

impl ViewTouch {
    /// True while a handle is being dragged.
    pub fn dragging(&self) -> bool {
        self.state == State::Dragging
    }
    /// True while a finger works the view (a drag, an orbit, a pinch): the picture is changing.
    pub fn busy(&self) -> bool {
        !matches!(self.state, State::Idle)
    }

    /// One frame: what to do. `handle_at(x, y)` says whether a handle is under a new press.
    pub fn step(&mut self, i: &TouchInput, handle_at: impl FnOnce(f32, f32) -> bool) -> Vec<Action> {
        let mut out = Vec::new();
        if i.inside && i.wheel != 0.0 {
            out.push(Action::Zoom(1.15f32.powf(i.wheel)));
        }
        // a desktop's right or middle drag slides the view
        if i.alt_held {
            if let Some((lx, ly)) = self.alt_last {
                if i.x != lx || i.y != ly {
                    out.push(Action::Pan(i.x - lx, i.y - ly));
                }
                self.alt_last = Some((i.x, i.y));
            } else if i.inside {
                self.alt_last = Some((i.x, i.y));
            }
        } else {
            self.alt_last = None;
        }
        let pressed = i.down && !self.was_down;
        self.was_down = i.down;
        if i.pinch {
            match self.state {
                State::Dragging => out.push(Action::DragEnd(false)),
                State::Pinching { cx, cy } if i.center.0 != cx || i.center.1 != cy => {
                    out.push(Action::Pan(i.center.0 - cx, i.center.1 - cy));
                }
                _ => {}
            }
            let starts_here = !matches!(self.state, State::Pinching { .. });
            if starts_here && !i.inside && matches!(self.state, State::Idle) {
                return out; // two fingers that went down somewhere else
            }
            if (i.pinch_delta - 1.0).abs() > 1e-4 && i.pinch_delta > 0.0 {
                out.push(Action::Zoom(i.pinch_delta));
            }
            self.state = State::Pinching { cx: i.center.0, cy: i.center.1 };
            self.last_tap = None;
            return out;
        }
        match self.state {
            State::Pinching { .. } => {
                self.state = if i.down { State::Waiting } else { State::Idle };
            }
            State::Waiting => {
                if !i.down {
                    self.state = State::Idle;
                }
            }
            State::Idle => {
                if pressed && i.inside && !i.alt_held {
                    if handle_at(i.x, i.y) {
                        self.state = State::Dragging;
                        out.push(Action::DragBegin(i.x, i.y));
                    } else {
                        self.state = State::Pending { sx: i.x, sy: i.y, t: i.now };
                    }
                }
            }
            State::Pending { sx, sy, t } => {
                if i.down {
                    let (dx, dy) = (i.x - sx, i.y - sy);
                    if dx * dx + dy * dy > SLOP * SLOP {
                        out.push(orbit(dx, dy));
                        self.state = State::Orbiting { lx: i.x, ly: i.y };
                    } else if i.now - t >= LONG_PRESS_SECONDS {
                        // held still: a long press (the lift that follows is not a tap)
                        out.push(Action::LongPress(sx, sy));
                        self.last_tap = None;
                        self.state = State::Waiting;
                    }
                } else {
                    let double = matches!(self.last_tap, Some((tx, ty, t))
                        if i.now - t <= DOUBLE_TAP_SECONDS && (sx - tx).hypot(sy - ty) <= DOUBLE_TAP_POINTS);
                    if double {
                        out.push(Action::DoubleTap(sx, sy));
                        self.last_tap = None;
                    } else {
                        out.push(Action::Tap(sx, sy));
                        self.last_tap = Some((sx, sy, i.now));
                    }
                    self.state = State::Idle;
                }
            }
            State::Orbiting { lx, ly } => {
                if i.down {
                    if i.x != lx || i.y != ly {
                        out.push(orbit(i.x - lx, i.y - ly));
                    }
                    self.state = State::Orbiting { lx: i.x, ly: i.y };
                } else {
                    self.state = State::Idle;
                }
            }
            State::Dragging => {
                if i.down {
                    out.push(Action::DragMove(i.x, i.y));
                } else {
                    out.push(Action::DragEnd(true));
                    self.state = State::Idle;
                }
            }
        }
        out
    }
}

/// A finger moved (dx, dy) points: the camera turns so the scene follows it.
fn orbit(dx: f32, dy: f32) -> Action {
    Action::Orbit(-dx * ORBIT_DEGREES_PER_POINT, dy * ORBIT_DEGREES_PER_POINT)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn at(x: f32, y: f32, down: bool, now: f64) -> TouchInput {
        TouchInput { x, y, down, inside: true, now, pinch_delta: 1.0, ..Default::default() }
    }
    fn run(t: &mut ViewTouch, i: TouchInput) -> Vec<Action> {
        t.step(&i, |_, _| false)
    }

    #[test]
    fn a_tap_selects_and_a_second_tap_frames() {
        let mut t = ViewTouch::default();
        assert!(run(&mut t, at(100.0, 100.0, true, 0.0)).is_empty());
        assert_eq!(run(&mut t, at(102.0, 101.0, false, 0.1)), [Action::Tap(100.0, 100.0)]);
        run(&mut t, at(104.0, 99.0, true, 0.2));
        assert_eq!(run(&mut t, at(104.0, 99.0, false, 0.25)), [Action::DoubleTap(104.0, 99.0)]);
        // a third tap is a plain tap again; a late second tap too
        run(&mut t, at(104.0, 99.0, true, 0.3));
        assert_eq!(run(&mut t, at(104.0, 99.0, false, 0.32)), [Action::Tap(104.0, 99.0)]);
        run(&mut t, at(104.0, 99.0, true, 1.0));
        assert_eq!(run(&mut t, at(104.0, 99.0, false, 1.02)), [Action::Tap(104.0, 99.0)]);
    }

    #[test]
    fn a_finger_held_still_is_a_long_press() {
        let mut t = ViewTouch::default();
        run(&mut t, at(100.0, 100.0, true, 0.0));
        assert!(run(&mut t, at(102.0, 100.0, true, 0.3)).is_empty());
        assert_eq!(run(&mut t, at(102.0, 101.0, true, 0.55)), [Action::LongPress(100.0, 100.0)]);
        assert!(run(&mut t, at(102.0, 101.0, true, 0.9)).is_empty()); // once
        assert!(run(&mut t, at(102.0, 101.0, false, 1.0)).is_empty()); // the lift is not a tap
                                                                       // a quick tap after it is a plain tap, not a double tap
        run(&mut t, at(100.0, 100.0, true, 1.1));
        assert_eq!(run(&mut t, at(100.0, 100.0, false, 1.15)), [Action::Tap(100.0, 100.0)]);
        // moving before the time is up orbits instead
        let mut m = ViewTouch::default();
        run(&mut m, at(100.0, 100.0, true, 0.0));
        assert!(matches!(run(&mut m, at(130.0, 100.0, true, 0.2))[..], [Action::Orbit(..)]));
        assert!(run(&mut m, at(130.0, 100.0, true, 0.8)).is_empty());
    }

    #[test]
    fn a_drag_on_empty_space_orbits() {
        let mut t = ViewTouch::default();
        run(&mut t, at(100.0, 100.0, true, 0.0));
        assert!(run(&mut t, at(104.0, 100.0, true, 0.01)).is_empty()); // inside the slop
        let a = run(&mut t, at(120.0, 110.0, true, 0.02));
        assert_eq!(a, [Action::Orbit(-20.0 * ORBIT_DEGREES_PER_POINT, 10.0 * ORBIT_DEGREES_PER_POINT)]);
        assert!(t.busy());
        assert_eq!(run(&mut t, at(130.0, 110.0, true, 0.03)), [Action::Orbit(-10.0 * ORBIT_DEGREES_PER_POINT, 0.0)]);
        assert!(run(&mut t, at(130.0, 110.0, false, 0.04)).is_empty()); // a lift after a drag is not a tap
        assert!(!t.busy());
    }

    #[test]
    fn a_handle_drags_until_the_finger_lifts() {
        let mut t = ViewTouch::default();
        assert_eq!(t.step(&at(50.0, 60.0, true, 0.0), |x, y| x == 50.0 && y == 60.0), [Action::DragBegin(50.0, 60.0)]);
        assert!(t.dragging());
        assert_eq!(run(&mut t, at(70.0, 60.0, true, 0.1)), [Action::DragMove(70.0, 60.0)]);
        assert_eq!(run(&mut t, at(70.0, 60.0, false, 0.2)), [Action::DragEnd(true)]);
        assert!(!t.dragging());
    }

    #[test]
    fn two_fingers_slide_and_pinch_and_cancel_a_drag() {
        let mut t = ViewTouch::default();
        t.step(&at(50.0, 60.0, true, 0.0), |_, _| true);
        let mut p = at(50.0, 60.0, true, 0.1);
        p.pinch = true;
        p.center = (200.0, 200.0);
        assert_eq!(run(&mut t, p), [Action::DragEnd(false)]);
        p.center = (210.0, 195.0);
        p.pinch_delta = 1.25;
        assert_eq!(run(&mut t, p), [Action::Pan(10.0, -5.0), Action::Zoom(1.25)]);
        // one finger lifts: nothing until the other lifts too, and no tap
        assert!(run(&mut t, at(60.0, 60.0, true, 0.3)).is_empty());
        assert!(run(&mut t, at(90.0, 60.0, true, 0.35)).is_empty());
        assert!(run(&mut t, at(90.0, 60.0, false, 0.4)).is_empty());
        assert!(!t.busy());
    }

    #[test]
    fn outside_presses_and_desktop_stand_ins() {
        let mut t = ViewTouch::default();
        let mut o = at(10.0, 10.0, true, 0.0);
        o.inside = false;
        assert!(run(&mut t, o).is_empty());
        o.down = false;
        assert!(run(&mut t, o).is_empty()); // a press that began on a button is not a tap on the view
        let mut w = at(10.0, 10.0, false, 1.0);
        w.wheel = 1.0;
        assert_eq!(run(&mut t, w), [Action::Zoom(1.15)]);
        let mut a = at(10.0, 10.0, false, 1.1);
        a.alt_held = true;
        assert!(run(&mut t, a).is_empty());
        a.x = 25.0;
        assert_eq!(run(&mut t, a), [Action::Pan(15.0, 0.0)]);
    }
}
