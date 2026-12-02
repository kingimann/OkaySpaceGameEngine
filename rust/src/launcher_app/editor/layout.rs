//! Where the editor's parts go, worked out from the screen's size alone (no drawing, so it is tested on its own). A phone (a
//! page under 700 points wide): the top bar, the Scene view, and at the bottom the toolbar (big buttons with words, in a
//! thumb's reach) with Objects or Object Settings opening as a panel above it. A tablet or a computer (700 points or more):
//! Objects on the left, the Scene view in the middle with the toolbar under it, and Object Settings on the right, all at once.
//! Also where the selected object's buttons float (above it, else under it, always inside the view). Written from the
//! platforms' size classes (a compact width under about 700 points) and their 44-point touch targets; our own code.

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
    /// The toolbar: Add, the tools, Undo, More (a phone: across the bottom; a tablet: under the view).
    pub toolbar: R,
    /// True on a tablet or a computer: everything side by side.
    pub split: bool,
}

/// A page this wide or wider shows Objects, the view and Object Settings side by side.
pub const SPLIT_MIN_WIDTH: f32 = 700.0;
pub const BAR_H: f32 = 56.0;
/// The toolbar's height: a 44-point button with its word under it, and room around.
pub const TOOLBAR_H: f32 = 64.0;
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
        let mid = R::new(objects.x + objects.w, below, w - OBJECTS_W - settings_w, body_h);
        let view = R::new(mid.x, mid.y, mid.w, mid.h - TOOLBAR_H);
        let toolbar = R::new(mid.x, view.y + view.h, mid.w, TOOLBAR_H);
        return Layout { bar, view, objects: Some(objects), settings: Some(settings), toolbar, split: true };
    }
    let toolbar = R::new(x, y + h - TOOLBAR_H, w, TOOLBAR_H);
    let room = toolbar.y - below;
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
    Layout { bar, view, objects, settings, toolbar, split: false }
}

/// `n` equal slots across `r` (the toolbar's buttons).
pub fn slots(r: R, n: usize) -> Vec<R> {
    let n = n.max(1);
    let w = r.w / n as f32;
    (0..n).map(|i| R::new(r.x + w * i as f32, r.y, w, r.h)).collect()
}

/// Where the selected object's buttons (a bar `w` x `h`) float: centred over the object's box on the screen (`sel`: left, top,
/// right, bottom), `gap` above it; under it when there is no room above; kept inside the view with a margin. None when the
/// object is not on the screen.
pub fn context_bar(sel: Option<(f32, f32, f32, f32)>, view: R, w: f32, h: f32, gap: f32) -> Option<R> {
    let (l, t, r, b) = sel?;
    let m = 8.0;
    if r < view.x || l > view.x + view.w || b < view.y || t > view.y + view.h {
        return None;
    }
    let lo_x = view.x + m;
    let hi_x = (view.x + view.w - m - w).max(lo_x);
    let x = ((l + r) * 0.5 - w * 0.5).clamp(lo_x, hi_x);
    let above = t - gap - h;
    let below = b + gap;
    let y = if above >= view.y + m {
        above
    } else if below + h <= view.y + view.h - m {
        below
    } else {
        view.y + m // a big object: at the top of the view, over it
    };
    Some(R::new(x, y, w, h))
}

/// The box around a selection's overlay records (picture pixels, `rec` as okay_view_overlay gives them: [kind, x0, y0, x1, y1,
/// ...]) on the screen: scaled by (1/sx, 1/sy) and moved to the view's corner. Only the outline and the handles count.
pub fn overlay_bounds(
    rec: &[f32],
    record: usize,
    kinds: std::ops::RangeInclusive<i32>,
    at: (f32, f32),
    sx: f32,
    sy: f32,
) -> Option<(f32, f32, f32, f32)> {
    let mut b: Option<(f32, f32, f32, f32)> = None;
    for r in rec.chunks(record.max(1)) {
        if r.len() < 5 || !kinds.contains(&(r[0] as i32)) {
            continue;
        }
        for (px, py) in [(r[1], r[2]), (r[3], r[4])] {
            if px == 0.0 && py == 0.0 {
                continue; // a point's unused second corner
            }
            let (x, y) = (at.0 + px / sx.max(1e-6), at.1 + py / sy.max(1e-6));
            b = Some(match b {
                None => (x, y, x, y),
                Some((l, t, rr, bb)) => (l.min(x), t.min(y), rr.max(x), bb.max(y)),
            });
        }
    }
    b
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
        assert_eq!(l.toolbar, R::new(0.0, 760.0 - TOOLBAR_H, 390.0, TOOLBAR_H));
        assert_eq!(l.view.y + l.view.h, 760.0 - TOOLBAR_H);
        assert_eq!((l.objects, l.settings), (None, None));
        let o = layout(0.0, 0.0, 390.0, 760.0, 47.0, Panel::Settings);
        let s = o.settings.unwrap();
        assert!(o.objects.is_none());
        assert_eq!(s.y, o.view.y + o.view.h);
        assert_eq!(s.y + s.h, 760.0 - TOOLBAR_H);
        assert!(o.view.h >= 120.0 && s.h >= 200.0);
    }

    #[test]
    fn a_tablet_shows_everything_side_by_side() {
        let l = layout(0.0, 0.0, 1024.0, 1280.0, 24.0, Panel::None);
        assert!(l.split);
        let (o, s) = (l.objects.unwrap(), l.settings.unwrap());
        assert_eq!(o.w, OBJECTS_W);
        assert_eq!(l.view.x, o.w);
        assert_eq!(l.view.x + l.view.w, s.x);
        // the toolbar under the view, as wide as it, reaching the bottom
        assert_eq!((l.toolbar.x, l.toolbar.w, l.toolbar.y), (l.view.x, l.view.w, l.view.y + l.view.h));
        assert_eq!(l.toolbar.y + l.toolbar.h, 1280.0);
        assert_eq!(s.x + s.w, 1024.0);
        assert!(!layout(0.0, 0.0, 699.0, 900.0, 0.0, Panel::None).split);
        // a short screen never panics and keeps the view
        let tiny = layout(0.0, 0.0, 390.0, 300.0, 0.0, Panel::Objects);
        assert!(tiny.view.h >= 0.0 && tiny.objects.unwrap().h >= 0.0);
        assert!(layout(0.0, 0.0, 700.0, 900.0, 0.0, Panel::None).split);
    }

    #[test]
    fn toolbar_slots_are_finger_sized() {
        let s = slots(R::new(0.0, 700.0, 390.0, TOOLBAR_H), 7);
        assert_eq!(s.len(), 7);
        assert!(s.iter().all(|r| r.w >= 44.0 && r.h >= 44.0));
        assert_eq!(s[6].x + s[6].w, 390.0);
        assert_eq!(slots(R::new(0.0, 0.0, 10.0, 10.0), 0).len(), 1);
    }

    #[test]
    fn the_context_bar_floats_above_then_below_and_stays_inside() {
        let view = R::new(0.0, 100.0, 390.0, 500.0);
        // room above: centred over the object, the gap above its top
        let r = context_bar(Some((150.0, 300.0, 250.0, 400.0)), view, 200.0, 52.0, 12.0).unwrap();
        assert_eq!((r.x, r.y), (100.0, 300.0 - 12.0 - 52.0));
        // near the top: under it
        let r = context_bar(Some((150.0, 120.0, 250.0, 300.0)), view, 200.0, 52.0, 12.0).unwrap();
        assert_eq!(r.y, 312.0);
        // filling the view: at the top of the view
        let r = context_bar(Some((0.0, 105.0, 390.0, 595.0)), view, 200.0, 52.0, 12.0).unwrap();
        assert_eq!(r.y, 108.0);
        // at the left edge: kept inside
        let r = context_bar(Some((-50.0, 300.0, 20.0, 350.0)), view, 200.0, 52.0, 12.0).unwrap();
        assert_eq!(r.x, 8.0);
        // off the screen, or nothing selected: no bar
        assert!(context_bar(Some((400.0, 300.0, 500.0, 350.0)), view, 200.0, 52.0, 12.0).is_none());
        assert!(context_bar(None, view, 200.0, 52.0, 12.0).is_none());
    }

    #[test]
    fn the_overlay_box_on_the_screen() {
        // an outline line and a point (its second corner unused), in picture pixels at half the view's size
        let rec = [4.0, 10.0, 20.0, 30.0, 40.0, 0.0, 11.0, 50.0, 5.0, 0.0, 0.0, 0.0, 99.0, 0.0, 0.0, 500.0, 500.0, 0.0];
        let b = overlay_bounds(&rec, 6, 4..=11, (100.0, 200.0), 0.5, 0.5).unwrap();
        assert_eq!(b, (120.0, 210.0, 200.0, 280.0));
        assert!(overlay_bounds(&[], 6, 4..=11, (0.0, 0.0), 1.0, 1.0).is_none());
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
