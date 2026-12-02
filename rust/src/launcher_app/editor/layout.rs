//! Where the editor's parts go, worked out from the screen's size alone (no drawing, so it is tested on its own). A phone (a
//! page under 700 points wide): the top bar, the Scene view, and at the bottom a strip that opens Objects or Object Settings
//! as a panel over the lower part of the screen. A tablet or a computer (700 points or more): Objects on the left, the Scene
//! view in the middle and Object Settings on the right, all at once. Written from the platforms' size classes (a compact width
//! under about 700 points); our own code.

/// A rectangle in points.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct R {
    pub x: f32,
    pub y: f32,
    pub w: f32,
    pub h: f32,
}

impl R {
    pub fn new(x: f32, y: f32, w: f32, h: f32) -> R {
        R { x, y, w: w.max(0.0), h: h.max(0.0) }
    }
    pub fn contains(&self, px: f32, py: f32) -> bool {
        px >= self.x && px < self.x + self.w && py >= self.y && py < self.y + self.h
    }
}

/// Which panel a phone shows under the Scene view.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Panel {
    #[default]
    None,
    Objects,
    Settings,
}

/// The editor's parts on the screen.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Layout {
    /// Back, the project's name, Undo, Redo, Save, Play.
    pub bar: R,
    pub view: R,
    /// The object list, and Object Settings (a tablet: both; a phone: the one open, over the lower part).
    pub objects: Option<R>,
    pub settings: Option<R>,
    /// A phone's switcher at the bottom: Objects, Object Settings, Add.
    pub strip: Option<R>,
    /// True on a tablet or a computer: everything side by side.
    pub split: bool,
}

/// A page this wide or wider shows Objects, the view and Object Settings side by side.
pub const SPLIT_MIN_WIDTH: f32 = 700.0;
pub const BAR_H: f32 = 56.0;
pub const STRIP_H: f32 = 56.0;
pub const OBJECTS_W: f32 = 250.0;

/// The parts of a page at (x, y), `w` x `h`; `top` is the safe area's inset at the top (the notch), `panel` the phone's open panel.
pub fn layout(x: f32, y: f32, w: f32, h: f32, top: f32, panel: Panel) -> Layout {
    let bar = R::new(x, y + top, w, BAR_H);
    let below = bar.y + bar.h;
    if w >= SPLIT_MIN_WIDTH {
        let settings_w = if w >= 1000.0 { 340.0 } else { 300.0 };
        let body_h = y + h - below;
        let objects = R::new(x, below, OBJECTS_W, body_h);
        let settings = R::new(x + w - settings_w, below, settings_w, body_h);
        let view = R::new(objects.x + objects.w, below, w - OBJECTS_W - settings_w, body_h);
        return Layout { bar, view, objects: Some(objects), settings: Some(settings), strip: None, split: true };
    }
    let strip = R::new(x, y + h - STRIP_H, w, STRIP_H);
    let room = strip.y - below;
    let panel_h = if panel == Panel::None {
        0.0
    } else {
        // about half the room, at least 200 points, and the view keeps at least 120
        let hi = (room - 120.0).max(0.0);
        (room * 0.52).clamp(200.0f32.min(hi), hi)
    };
    let view = R::new(x, below, w, room - panel_h);
    let open = R::new(x, view.y + view.h, w, panel_h);
    let (objects, settings) = match panel {
        Panel::None => (None, None),
        Panel::Objects => (Some(open), None),
        Panel::Settings => (None, Some(open)),
    };
    Layout { bar, view, objects, settings, strip: Some(strip), split: false }
}

/// The size to draw the Scene view's picture at for a view of `w` x `h` points: one pixel per point, the long side at most
/// `max_edge` (a software picture on a phone: a bigger one costs more time than it shows).
pub fn picture_size(w: f32, h: f32, max_edge: i32) -> (i32, i32) {
    let (mut pw, mut ph) = (w.round().max(1.0) as i32, h.round().max(1.0) as i32);
    let long = pw.max(ph);
    if long > max_edge && max_edge > 0 {
        let k = max_edge as f32 / long as f32;
        pw = ((pw as f32 * k).round() as i32).max(1);
        ph = ((ph as f32 * k).round() as i32).max(1);
    }
    (pw, ph)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_phone_stacks_the_view_and_one_panel() {
        let l = layout(0.0, 0.0, 390.0, 760.0, 47.0, Panel::None);
        assert!(!l.split);
        assert_eq!(l.bar, R::new(0.0, 47.0, 390.0, BAR_H));
        assert_eq!(l.view.y, 47.0 + BAR_H);
        assert_eq!(l.strip, Some(R::new(0.0, 760.0 - STRIP_H, 390.0, STRIP_H)));
        assert_eq!(l.view.y + l.view.h, 760.0 - STRIP_H);
        assert_eq!((l.objects, l.settings), (None, None));
        let o = layout(0.0, 0.0, 390.0, 760.0, 47.0, Panel::Settings);
        let s = o.settings.unwrap();
        assert!(o.objects.is_none());
        assert_eq!(s.y, o.view.y + o.view.h);
        assert_eq!(s.y + s.h, 760.0 - STRIP_H);
        assert!(o.view.h >= 120.0 && s.h >= 200.0);
    }

    #[test]
    fn a_tablet_shows_everything_side_by_side() {
        let l = layout(0.0, 0.0, 1024.0, 1280.0, 24.0, Panel::None);
        assert!(l.split && l.strip.is_none());
        let (o, s) = (l.objects.unwrap(), l.settings.unwrap());
        assert_eq!(o.w, OBJECTS_W);
        assert_eq!(l.view.x, o.w);
        assert_eq!(l.view.x + l.view.w, s.x);
        assert_eq!(s.x + s.w, 1024.0);
        assert!(!layout(0.0, 0.0, 699.0, 900.0, 0.0, Panel::None).split);
        // a short screen never panics and keeps the view
        let tiny = layout(0.0, 0.0, 390.0, 300.0, 0.0, Panel::Objects);
        assert!(tiny.view.h >= 0.0 && tiny.objects.unwrap().h >= 0.0);
        assert!(layout(0.0, 0.0, 700.0, 900.0, 0.0, Panel::None).split);
    }

    #[test]
    fn contains_and_picture_sizes() {
        let r = R::new(10.0, 10.0, 20.0, 20.0);
        assert!(r.contains(10.0, 29.9) && !r.contains(30.0, 15.0) && !r.contains(9.9, 15.0));
        assert_eq!(picture_size(390.0, 500.4, 1024), (390, 500));
        assert_eq!(picture_size(2048.0, 1024.0, 1024), (1024, 512));
        assert_eq!(picture_size(0.0, 0.0, 1024), (1, 1));
    }
}
