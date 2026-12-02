//! The app's widgets: one button set, one card, one list-row style, badges, avatars, empty states and placeholders, all drawn
//! from [`super::style`] through the Engine C interface's drawing calls (okay_ui_rect, okay_ui_icon, okay_ui_hit...). Every page
//! uses these and nothing else, so the app looks the same everywhere. Each widget draws at the cursor, the width of the column
//! (unless it says otherwise), and moves the cursor past itself.

use super::style::{self, radius, space, text, Look, BUTTON_H};
use crate::{Frame, Icon, Rgba};

/// What a button means.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Variant {
    /// The one main action of a screen: filled with the accent.
    Primary,
    /// Another action: a soft fill.
    Secondary,
    /// A suggested action that is not the main one: the accent, see-through.
    Tonal,
    /// Deletes or ends something: red.
    Destructive,
    /// Text only (a link-like action).
    Plain,
}

/// One row of a grouped list.
#[derive(Clone, Debug, Default)]
pub struct Row {
    /// An icon on a coloured tile at the start.
    pub icon: Option<(Icon, Rgba)>,
    /// Or a person's avatar (their name: initials and a steady colour), with a presence dot when Some(true).
    pub avatar: Option<(String, Option<bool>)>,
    /// Or a small cover picture (a scene path; its title gives the no-cover art's colour).
    pub thumb: Option<String>,
    pub title: String,
    pub sub: Option<String>,
    /// Text at the right edge (dim).
    pub value: Option<String>,
    /// A coloured pill at the right edge.
    pub badge: Option<(String, Rgba)>,
    pub chevron: bool,
    /// The title's colour (danger rows); None = the text colour.
    pub tint: Option<Rgba>,
    /// A small unread dot before the title.
    pub dot: bool,
    /// Rows nested in a tree: points to move the content right.
    pub indent: f32,
    /// Drawn as chosen (the accent's tonal fill).
    pub selected: bool,
    /// A dense list (the Editor's objects): 44 points high, a smaller tile.
    pub compact: bool,
}

impl Row {
    pub fn new(title: impl Into<String>) -> Row {
        Row { title: title.into(), ..Default::default() }
    }
    pub fn icon(mut self, i: Icon, tile: Rgba) -> Row {
        self.icon = Some((i, tile));
        self
    }
    #[allow(clippy::should_implement_trait)]
    pub fn sub(mut self, s: impl Into<String>) -> Row {
        let s = s.into();
        self.sub = if s.is_empty() { None } else { Some(s) };
        self
    }
    pub fn value(mut self, s: impl Into<String>) -> Row {
        self.value = Some(s.into());
        self
    }
    pub fn badge(mut self, s: impl Into<String>, c: Rgba) -> Row {
        self.badge = Some((s.into(), c));
        self
    }
    pub fn chevron(mut self) -> Row {
        self.chevron = true;
        self
    }
    pub fn tint(mut self, c: Rgba) -> Row {
        self.tint = Some(c);
        self
    }
    pub fn avatar(mut self, name: impl Into<String>, online: Option<bool>) -> Row {
        self.avatar = Some((name.into(), online));
        self
    }
    pub fn thumb(mut self, art: impl Into<String>) -> Row {
        self.thumb = Some(art.into());
        self
    }
}

/// The design system for one frame: its colours, whether it is a phone, and the clock.
#[derive(Clone, Copy, Debug)]
pub struct Kit {
    pub l: Look,
    pub phone: bool,
    pub now: f64,
    /// The column's width: every full-width widget is this wide.
    pub col: f32,
    /// Something lies over this layer (a sheet): its widgets draw but take no taps.
    pub blocked: bool,
    /// Reduce motion: pressed things darken but do not shrink.
    pub still: bool,
}

impl Kit {
    pub fn new(f: &Frame, phone: bool, now: f64) -> Kit {
        Kit { l: Look::of(f), phone, now, col: f.width, blocked: false, still: false }
    }

    /// This kit for a column `col` wide.
    pub fn with_col(mut self, col: f32) -> Kit {
        self.col = col;
        self
    }

    /// A hit area, inert while the layer is blocked.
    pub fn hit(&self, f: &mut Frame, id: &str, x: f32, y: f32, w: f32, h: f32) -> crate::Hit {
        if self.blocked {
            crate::Hit::default()
        } else {
            // a small control still gets a 44-point area around it (the mark keeps its size)
            let (hx, hw) = style::centred_hit(x + w * 0.5, w);
            let (hy, hh) = style::centred_hit(y + h * 0.5, h);
            f.hit(id, hx, hy, hw, hh)
        }
    }

    /// How pressed the button or row `id` looks (0..1): on while held, fading after the finger lifts (a quick tap still shows).
    pub fn press(&self, id: &str, held: bool) -> f32 {
        super::motion::press_amount(id, held && !self.blocked, self.now)
    }

    // ---- text ------------------------------------------------------------------------------------------------------------

    /// Text drawn a hair heavier (twice, half a point apart): titles, which have no bold face of their own.
    pub fn strong(&self, f: &mut Frame, x: f32, y: f32, s: &str, c: Rgba, size: f32) {
        f.draw_text(x, y, s, c, size);
        f.draw_text(x + 0.5, y, s, c, size);
    }

    /// The width of `s` at `size`.
    pub fn width(&self, f: &Frame, s: &str, size: f32) -> f32 {
        f.measure(s, size).0
    }

    /// Wrapped text at the cursor, `width` wide (<= 0: the column); returns its height.
    pub fn para(&self, f: &mut Frame, s: &str, size: f32, c: Rgba, width: f32) -> f32 {
        let (x, y) = f.cursor();
        let w = if width > 0.0 { width } else { self.col };
        let h = self.para_at(f, x, y, s, size, c, w, false);
        f.reserve(w, h);
        h
    }

    /// Wrapped text at (x, y) (`centre`: each line centred in `w`); returns its height. Draws nothing for "".
    #[allow(clippy::too_many_arguments)]
    pub fn para_at(&self, f: &mut Frame, x: f32, y: f32, s: &str, size: f32, c: Rgba, w: f32, centre: bool) -> f32 {
        if s.is_empty() {
            return 0.0;
        }
        let lines = style::wrap(s, w, |t| f.measure(t, size).0);
        let lh = (size * 1.36).round();
        for (i, line) in lines.iter().enumerate() {
            let lx = if centre { x + (w - f.measure(line, size).0) * 0.5 } else { x };
            f.draw_text(lx, y + i as f32 * lh, line, c, size);
        }
        lines.len() as f32 * lh
    }

    /// The size `s` takes wrapped to `w`: its widest line and its height (the same wrap [`Kit::para_at`] draws, so a box sized
    /// with it always holds the text: a chat bubble, a card).
    pub fn para_size(&self, f: &Frame, s: &str, size: f32, w: f32) -> (f32, f32) {
        if s.is_empty() {
            return (0.0, 0.0);
        }
        let lines = style::wrap(s, w, |t| f.measure(t, size).0);
        let widest = lines.iter().map(|l| f.measure(l, size).0).fold(0.0f32, f32::max);
        (widest.min(w), lines.len() as f32 * (size * 1.36).round())
    }

    /// The height `s` takes wrapped to `w`.
    pub fn para_height(&self, f: &Frame, s: &str, size: f32, w: f32) -> f32 {
        self.para_size(f, s, size, w).1
    }

    /// A section's heading with an optional action at its right ("See all"): true when the action was tapped.
    pub fn section(&self, f: &mut Frame, title: &str, action: Option<&str>) -> bool {
        let (x, y) = f.cursor();
        let w = self.col;
        let top = y + space::L + space::XS;
        self.strong(f, x + 2.0, top, title, self.l.text, text::HEADLINE);
        let mut tapped = false;
        if let Some(a) = action {
            let aw = self.width(f, a, text::BODY);
            let hit = self.hit(f, &format!("##sec{}", title), x + w - aw - 12.0, top - 12.0, aw + 12.0, style::TOUCH);
            let c = if hit.held { self.l.accent_text_held } else { self.l.accent_text };
            f.draw_text(x + w - aw, top + 2.0, a, c, text::BODY);
            tapped = hit.pressed;
        }
        f.reserve(w, space::L + space::XS + text::HEADLINE * 1.3 + space::S);
        tapped
    }

    // ---- surfaces --------------------------------------------------------------------------------------------------------

    /// A card's surface over (x, y, w, h): the card colour (pressed: one step lighter) and a hairline edge.
    pub fn card(&self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, pressed: bool) {
        f.fill_rect(x, y, w, h, if pressed { self.l.card_pressed } else { self.l.card }, radius::LARGE);
        f.stroke_rect(x, y, w, h, self.l.line, radius::LARGE, 1.0);
    }

    /// A placeholder that pulses gently while its content loads.
    pub fn skeleton(&self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, r: f32) {
        let pulse = 0.5 + 0.5 * ((self.now * 3.0).sin() as f32);
        f.fill_rect(x, y, w, h, self.l.fill.mix(self.l.fill_pressed, pulse), r);
    }

    /// A list of `n` placeholder rows in a card (while friends or notifications load).
    pub fn skeleton_rows(&self, f: &mut Frame, n: usize) {
        let (x, y) = f.cursor();
        let w = self.col;
        let h = n as f32 * 64.0;
        self.card(f, x, y, w, h, false);
        for i in 0..n {
            let ry = y + i as f32 * 64.0;
            self.skeleton(f, x + 16.0, ry + 14.0, 36.0, 36.0, 18.0);
            self.skeleton(f, x + 64.0, ry + 17.0, (w - 140.0).max(60.0) * if i % 2 == 0 { 0.7 } else { 0.5 }, 12.0, 6.0);
            self.skeleton(f, x + 64.0, ry + 37.0, (w - 140.0).max(60.0) * 0.4, 10.0, 5.0);
        }
        f.reserve(w, h + space::M);
    }

    // ---- small parts -----------------------------------------------------------------------------------------------------

    /// A pill with `s` in `c` on a see-through `c`; returns its width.
    pub fn badge(&self, f: &mut Frame, x: f32, y: f32, s: &str, c: Rgba) -> f32 {
        let tw = self.width(f, s, text::CAPTION);
        let w = tw + 16.0;
        f.fill_rect(x, y, w, 22.0, c.alpha(0.2), radius::PILL);
        f.draw_text(x + 8.0, y + 3.5, s, self.l.tint_text(c), text::CAPTION);
        w
    }

    /// The width a badge with `s` takes.
    pub fn badge_width(&self, f: &Frame, s: &str) -> f32 {
        self.width(f, s, text::CAPTION) + 16.0
    }

    /// A round avatar: a picture is not loaded yet, so it is the initials on the person's steady colour.
    pub fn avatar(&self, f: &mut Frame, cx: f32, cy: f32, r: f32, name: &str) {
        f.fill_circle(cx, cy, r, style::avatar_color(name));
        let ini = style::initials(name);
        let size = (r * 0.78).max(11.0);
        let (tw, th) = f.measure(&ini, size);
        self.strong(f, cx - tw * 0.5, cy - th * 0.5, &ini, style::on_color(style::avatar_color(name)), size);
    }

    /// An icon on a rounded coloured tile (settings rows, shortcuts).
    pub fn tile(&self, f: &mut Frame, x: f32, y: f32, s: f32, icon: Icon, c: Rgba) {
        f.fill_rect(x, y, s, s, c, s * 0.28);
        f.icon(icon, x + s * 0.5, y + s * 0.5, s * 0.6, style::on_color(c));
    }

    // ---- buttons ---------------------------------------------------------------------------------------------------------

    /// The colours of a button: (fill, text), `p` (0..1) of the way from at rest to held.
    fn button_colors(&self, v: Variant, p: f32) -> (Rgba, Rgba) {
        let l = &self.l;
        let (rest, held, fg) = match v {
            Variant::Primary => (l.accent, l.accent_pressed, l.on_accent),
            Variant::Secondary => (l.fill, l.fill_pressed, l.text),
            Variant::Tonal => (l.tonal, l.accent.alpha(0.3), l.accent_text),
            Variant::Destructive => (l.danger.alpha(0.16), l.danger.alpha(0.28), l.danger),
            Variant::Plain => (l.fill.alpha(0.0), l.fill, l.accent_text),
        };
        let fill = if p <= 0.0 { rest } else { rest.mix(held, p) };
        (if v == Variant::Plain && p <= 0.0 { Rgba(0) } else { fill }, fg)
    }

    /// A button over (x, y, w, h) that does not move the cursor: the label, an icon before it, pressed feedback (a shade darker
    /// and 3% smaller while held, easing back after the finger lifts), greyed out and inert when `enabled` is false. True when
    /// tapped.
    #[allow(clippy::too_many_arguments)]
    pub fn button_at(
        &self,
        f: &mut Frame,
        id: &str,
        x: f32,
        y: f32,
        w: f32,
        h: f32,
        label: &str,
        icon: Option<Icon>,
        v: Variant,
        enabled: bool,
    ) -> bool {
        let hit = if enabled { self.hit(f, id, x, y, w, h) } else { Default::default() };
        let p = if enabled { self.press(id, hit.held) } else { 0.0 };
        let (mut fill, mut fg) = self.button_colors(v, p);
        if !enabled {
            fill = if v == Variant::Plain { Rgba(0) } else { self.l.fill };
            fg = self.l.faint;
        }
        // shrinks about its centre to 97% (whole points' halves, so a still button never moves by a fraction)
        let (ix, iy) = if self.still { (0.0, 0.0) } else { ((w * 0.015 * p * 2.0).round() * 0.5, (h * 0.015 * p * 2.0).round() * 0.5) };
        let r = (h * 0.5).min(radius::MEDIUM + 2.0);
        if fill.0 != 0 {
            f.fill_rect(x + ix, y + iy, w - 2.0 * ix, h - 2.0 * iy, fill, r);
        }
        let size = if h >= 44.0 { text::HEADLINE - 1.0 } else { text::BODY - 1.0 };
        let (tw, th) = f.measure(label, size);
        let isz = if h >= 44.0 { 20.0 } else { 17.0 };
        let gap = if icon.is_some() && !label.is_empty() { 8.0 } else { 0.0 };
        let total = tw + if icon.is_some() { isz + gap } else { 0.0 };
        let mut cx = x + (w - total) * 0.5;
        if let Some(i) = icon {
            f.icon(i, cx + isz * 0.5, y + h * 0.5, isz, fg);
            cx += isz + gap;
        }
        if !label.is_empty() {
            self.strong(f, cx, y + (h - th) * 0.5, label, fg, size);
        }
        hit.pressed
    }

    /// A full-width button at the cursor (48 points high).
    pub fn button(&self, f: &mut Frame, id: &str, label: &str, icon: Option<Icon>, v: Variant) -> bool {
        self.button_ex(f, id, label, icon, v, true)
    }
    pub fn button_ex(&self, f: &mut Frame, id: &str, label: &str, icon: Option<Icon>, v: Variant, enabled: bool) -> bool {
        let (x, y) = f.cursor();
        let w = self.col;
        let r = self.button_at(f, id, x, y, w, BUTTON_H, label, icon, v, enabled);
        f.reserve(w, BUTTON_H + space::S);
        r
    }
    /// Two buttons side by side across the column: which one was tapped (0 or 1).
    pub fn button_pair(
        &self,
        f: &mut Frame,
        id: &str,
        a: (&str, Option<Icon>, Variant),
        b: (&str, Option<Icon>, Variant),
    ) -> Option<usize> {
        let (x, y) = f.cursor();
        let w = self.col;
        let bw = ((w - space::S) * 0.5).floor();
        let mut r = None;
        if self.button_at(f, &format!("{}a", id), x, y, bw, BUTTON_H, a.0, a.1, a.2, true) {
            r = Some(0);
        }
        if self.button_at(f, &format!("{}b", id), x + bw + space::S, y, bw, BUTTON_H, b.0, b.1, b.2, true) {
            r = Some(1);
        }
        f.reserve(w, BUTTON_H + space::S);
        r
    }

    /// A round icon button (44 points by default) centred on (cx, cy): `bg` None = no fill until pressed.
    #[allow(clippy::too_many_arguments)]
    pub fn icon_button(
        &self,
        f: &mut Frame,
        id: &str,
        cx: f32,
        cy: f32,
        size: f32,
        icon: Icon,
        c: Rgba,
        bg: Option<Rgba>,
        enabled: bool,
    ) -> bool {
        let hit = if enabled { self.hit(f, id, cx - size * 0.5, cy - size * 0.5, size, size) } else { Default::default() };
        let p = if enabled { self.press(id, hit.held) } else { 0.0 };
        let fill = match bg {
            Some(b) if p > 0.0 => b.mix(self.l.text, 0.12 * p),
            Some(b) => b,
            None if p > 0.0 => self.l.fill_pressed.alpha(p),
            None => Rgba(0),
        };
        if fill.0 != 0 {
            let shrink = if self.still { 0.0 } else { (2.0 * p).round() * 0.5 };
            f.fill_circle(cx, cy, size * 0.5 - shrink, fill);
        }
        f.icon(icon, cx, cy, size * 0.5, if enabled { c } else { self.l.faint });
        hit.pressed
    }

    // ---- lists -----------------------------------------------------------------------------------------------------------

    /// The height of a row.
    pub fn row_height(r: &Row) -> f32 {
        if r.compact {
            44.0
        } else if r.sub.is_some() {
            66.0
        } else {
            52.0
        }
    }

    /// A row of choices as pills across the column, wrapping onto more lines (the ones that are on: filled with the accent):
    /// sort orders and filters. The one tapped.
    pub fn chips(&self, f: &mut Frame, id: &str, items: &[(&str, bool)]) -> Option<usize> {
        let (x0, y0) = f.cursor();
        let h = 34.0;
        let (mut x, mut y) = (x0, y0);
        let mut tapped = None;
        for (i, (label, on)) in items.iter().enumerate() {
            let w = self.width(f, label, text::BODY - 1.0) + 28.0;
            if x > x0 && x + w > x0 + self.col {
                x = x0;
                y += h + space::S;
            }
            let hit = self.hit(f, &format!("{}#{}", id, i), x, y - 5.0, w, h + 10.0);
            let (fill, fg) = if *on {
                (if hit.held { self.l.accent_pressed } else { self.l.accent }, self.l.on_accent)
            } else {
                (if hit.held { self.l.fill_pressed } else { self.l.fill }, self.l.text)
            };
            f.fill_rect(x, y, w, h, fill, radius::PILL);
            let th = f.measure(label, text::BODY - 1.0).1;
            f.draw_text(x + 14.0, y + (h - th) * 0.5, label, fg, text::BODY - 1.0);
            if hit.pressed {
                tapped = Some(i);
            }
            x += w + space::S;
        }
        f.reserve(self.col, y - y0 + h + space::M);
        tapped
    }

    /// A grouped list (one card, rows split by inset hairlines, as a phone's settings): which row was tapped.
    pub fn group(&self, f: &mut Frame, id: &str, rows: &[Row]) -> Option<usize> {
        self.group_hold(f, id, rows, &mut |_, _| (false, false)).0
    }

    /// [`Kit::group`] where a row held down is told too: `hold(i, down)` is called for every row each frame with whether a finger
    /// is on it, and answers (fired, used): `fired` once when the hold is long enough (that row is the second answer), `used`
    /// while the press is a hold or a scroll, so the tap on letting go is dropped. Returns (the row tapped, the row held).
    pub fn group_hold(
        &self,
        f: &mut Frame,
        id: &str,
        rows: &[Row],
        hold: &mut dyn FnMut(usize, bool) -> (bool, bool),
    ) -> (Option<usize>, Option<usize>) {
        if rows.is_empty() {
            return (None, None);
        }
        let (x, y) = f.cursor();
        let w = self.col;
        let total: f32 = rows.iter().map(Kit::row_height).sum();
        self.card(f, x, y, w, total, false);
        let mut tapped = None;
        let mut held = None;
        let mut ry = y;
        for (i, r) in rows.iter().enumerate() {
            let h = Kit::row_height(r);
            let rid = format!("{}#{}", id, i);
            let hit = self.hit(f, &rid, x, ry, w, h);
            let (fired, used) = hold(i, hit.held);
            // the row lights while pressed and fades after the finger lifts
            let p = self.press(&rid, hit.held);
            if p > 0.0 || r.selected {
                let base = if r.selected { self.l.tonal } else { self.l.card_pressed.alpha(0.0) };
                let c = if p > 0.0 { base.mix(self.l.card_pressed, p) } else { base };
                f.clipped(x, ry, w, h, |f| f.fill_rect(x, y, w, total, c, radius::LARGE));
            }
            if fired {
                held = Some(i);
            } else if hit.pressed && !used {
                tapped = Some(i);
            }
            let text_x = self.row_body(f, r, x + r.indent, ry, w - r.indent, h);
            if i + 1 < rows.len() {
                f.line(text_x, ry + h, x + w, ry + h, self.l.line, 1.0);
            }
            ry += h;
        }
        f.reserve(w, total + space::L);
        (tapped, held)
    }

    /// One row's content over (x, y, w, h); returns where its text starts (the separator's start).
    fn row_body(&self, f: &mut Frame, r: &Row, x: f32, y: f32, w: f32, h: f32) -> f32 {
        let l = self.l;
        let cy = y + h * 0.5;
        let mut tx = x + space::L;
        if let Some((icon, c)) = r.icon {
            let ts = if r.compact { 26.0 } else { 30.0 };
            self.tile(f, tx, cy - ts * 0.5, ts, icon, c);
            tx += ts + space::M;
        } else if let Some((name, online)) = &r.avatar {
            self.avatar(f, tx + 19.0, cy, 19.0, name);
            if *online == Some(true) {
                f.fill_circle(tx + 33.0, cy + 13.0, 6.5, l.card);
                f.fill_circle(tx + 33.0, cy + 13.0, 4.5, l.success);
            }
            tx += 38.0 + space::M;
        } else if let Some(art) = &r.thumb {
            f.cover(art, &r.title, tx, cy - 21.0, 42.0, 42.0, 10.0);
            tx += 42.0 + space::M;
        }
        // The right side: chevron, badge, value.
        let mut right = x + w - space::L;
        if r.chevron {
            f.icon(Icon::ChevronRight, right - 6.0, cy, 14.0, l.faint);
            right -= 20.0;
        }
        if let Some((b, c)) = &r.badge {
            let bw = self.badge_width(f, b);
            self.badge(f, right - bw, cy - 11.0, b, *c);
            right -= bw + space::S;
        }
        if let Some(v) = &r.value {
            let v = style::fit(v, (right - tx) * 0.45, |t| f.measure(t, text::BODY).0);
            let vw = self.width(f, &v, text::BODY);
            f.draw_text(right - vw, cy - 10.0, &v, l.dim, text::BODY);
            right -= vw + space::S;
        }
        let room = (right - tx).max(20.0);
        // the unread dot follows the title, so the title and the line under it start at the same place
        let dot_room = if r.dot { 14.0 } else { 0.0 };
        let title = style::fit(&r.title, room - dot_room, |t| f.measure(t, text::HEADLINE - 1.0).0);
        let tc = r.tint.unwrap_or(l.text);
        let title_y = if r.sub.is_some() { cy - 20.0 } else { cy - 10.5 };
        self.strong(f, tx, title_y, &title, tc, text::HEADLINE - 1.0);
        if r.dot {
            let tw = self.width(f, &title, text::HEADLINE - 1.0);
            f.fill_circle(tx + tw + 10.0, title_y + (text::HEADLINE - 1.0) * 0.62, 4.0, l.accent);
        }
        if let Some(s) = &r.sub {
            let s = style::fit(s, room, |t| f.measure(t, text::BODY - 1.5).0);
            f.draw_text(tx, cy + 3.0, &s, l.dim, text::BODY - 1.5);
        }
        tx
    }

    // ---- empty states ----------------------------------------------------------------------------------------------------

    /// An empty state: a big icon on a soft disc, a title, a line and up to two buttons (primary, then secondary). Which
    /// button was tapped.
    #[allow(clippy::too_many_arguments)]
    pub fn empty(
        &self,
        f: &mut Frame,
        id: &str,
        icon: Icon,
        title: &str,
        line: &str,
        primary: Option<(&str, Icon)>,
        secondary: Option<&str>,
    ) -> Option<usize> {
        self.state(f, id, icon, self.l.accent, self.l.tonal, title, line, primary, secondary)
    }

    /// The one error state: something could not be read. A red mark, what happened in plain words (`line`), and "Try again".
    /// True when "Try again" was tapped.
    pub fn error(&self, f: &mut Frame, id: &str, title: &str, line: &str) -> bool {
        // a reason that starts by repeating the title says only what is new
        let line = match line.strip_prefix(title) {
            Some(rest) if !rest.trim_start_matches(['.', ' ']).is_empty() => rest.trim_start_matches(['.', ' ']),
            _ => line,
        };
        self.state(f, id, Icon::Info, self.l.danger, self.l.danger.alpha(0.16), title, line, Some(("Try again", Icon::Refresh)), None)
            == Some(0)
    }

    /// A read that failed (a server that said no, no connection, an answer that could not be read). With nothing to show yet it
    /// is the error state (red mark, why in plain words, Try again); with the last data still there it is a small note over that
    /// data. True when "Try again" was tapped.
    pub fn read_failed(&self, f: &mut Frame, id: &str, title: &str, why: &str, has_data: bool) -> bool {
        if has_data {
            self.note(f, Icon::Info, self.l.warning, &format!("Couldn't refresh. {}", why.trim()));
            false
        } else {
            self.error(f, id, title, why)
        }
    }

    /// An empty or error state in a tone (the icon's colour and the disc behind it).
    #[allow(clippy::too_many_arguments)]
    fn state(
        &self,
        f: &mut Frame,
        id: &str,
        icon: Icon,
        tone: Rgba,
        disc: Rgba,
        title: &str,
        line: &str,
        primary: Option<(&str, Icon)>,
        secondary: Option<&str>,
    ) -> Option<usize> {
        let (x, y) = f.cursor();
        let w = self.col;
        let mut cy = y + space::XL;
        f.fill_circle(x + w * 0.5, cy + 44.0, 44.0, disc);
        f.icon(icon, x + w * 0.5, cy + 44.0, 40.0, tone);
        cy += 88.0 + space::L;
        // a long title wraps (centred, three lines at most) instead of running off the screen
        let room = w - 2.0 * space::L;
        let lines = style::fit_lines(title, room, 3, |t| f.measure(t, text::TITLE).0);
        for (i, l) in lines.iter().enumerate() {
            let lw = self.width(f, l, text::TITLE);
            self.strong(f, x + (w - lw) * 0.5, cy + i as f32 * (text::TITLE * 1.3).round(), l, self.l.text, text::TITLE);
        }
        cy += lines.len() as f32 * (text::TITLE * 1.3).round() + text::TITLE * 0.1;
        let pw = (w - 2.0 * space::XL).min(320.0);
        cy += self.para_at(f, x + (w - pw) * 0.5, cy, line, text::BODY, self.l.dim, pw, true) + space::L;
        let bw = (w - 2.0 * space::XL).min(300.0);
        let bx = x + (w - bw) * 0.5;
        let mut r = None;
        if let Some((label, ic)) = primary {
            if self.button_at(f, &format!("{}p", id), bx, cy, bw, BUTTON_H, label, Some(ic), Variant::Primary, true) {
                r = Some(0);
            }
            cy += BUTTON_H + space::S;
        }
        if let Some(label) = secondary {
            if self.button_at(f, &format!("{}s", id), bx, cy, bw, BUTTON_H, label, None, Variant::Secondary, true) {
                r = Some(1);
            }
            cy += BUTTON_H + space::S;
        }
        f.reserve(w, cy - y + space::L);
        r
    }

    /// A message in a card with an icon (a failure, a note): not a button.
    pub fn note(&self, f: &mut Frame, icon: Icon, c: Rgba, s: &str) {
        let (x, y) = f.cursor();
        let w = self.col;
        let tw = w - 56.0 - space::L;
        let h = (self.para_height(f, s, text::BODY, tw) + 2.0 * space::M + 2.0).max(52.0);
        f.fill_rect(x, y, w, h, c.alpha(0.13), radius::MEDIUM);
        f.icon(icon, x + 26.0, y + h * 0.5, 20.0, c);
        let th = self.para_height(f, s, text::BODY, tw);
        self.para_at(f, x + 48.0, y + (h - th) * 0.5, s, text::BODY, self.l.text, tw, false);
        f.reserve(w, h + space::M);
    }

    /// A caption over a text field.
    pub fn label(&self, f: &mut Frame, s: &str) {
        let (x, y) = f.cursor();
        f.draw_text(x + 4.0, y, s, self.l.dim, text::CAPTION + 0.5);
        f.reserve(self.col, text::CAPTION * 1.45 + 2.0);
    }
}
