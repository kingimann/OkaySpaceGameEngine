//! The touch editor's 2D drawing and touches: the Add sheet's picture and tile map tiles, the photo picker, painting a tile map
//! by finger (the tools and the tile palette over the bottom of the Scene view, the brush's square under the finger, two
//! fingers still slide and zoom), the 2D part of Object Settings (picture, flip, layer, In front / Behind, Solid and Falls,
//! animation, a tile map's size), the layers' Show and Lock switches in Objects, the 2D rows of the More sheet (snap step,
//! camera kept in the level), and the panels over the editor (the project's pictures, how a tile set is cut, the animation
//! with its preview). Every button is one call of [`super::EditorView`] ([`super::twod`]). Made of the app's own widgets; the
//! owner's editor words (docs/design/editor_redesign.md: Object, Objects, Object Settings, Part) and plain labels with a
//! precise tooltip where a plain word would be wrong (rule 19f).

use super::layout::{Panel, R};
use super::screen::{sheet_row, Sym};
use super::tilemap::{self, Brush, Turn};
use super::twod::{self, has_part, prop_bool, prop_num, prop_text, Panel2D, PictureFor, LAYERS, TILE_MAPS};
use super::{AddItem, EditorView};
use crate::launcher_app::kit::{Kit, Variant};
use crate::launcher_app::style::{radius, space, text};
use crate::launcher_app::App;
use crate::{ffi, Frame, Icon, Picture, Rgba};

/// The ids of the Add sheet's 2D items (made here, not by object.create).
const ADD_PHOTO: &str = "app2d:photo";
const ADD_PICTURE: &str = "app2d:picture";
const ADD_TILEMAP: &str = "app2d:tilemap";

/// The Add sheet's 2D items: a picture from the phone or the project as a sprite, and a tile map.
pub(super) fn add_items_2d() -> Vec<AddItem> {
    let item = |id: &str, label: &str| AddItem { id: id.into(), label: label.into(), group: "Sprites".into(), template: false };
    vec![item(ADD_PHOTO, "Photo"), item(ADD_PICTURE, "Picture"), item(ADD_TILEMAP, "Tile map")]
}

/// The paint strip's height over the bottom of the view.
const STRIP_H: f32 = 176.0;
/// A palette tile's size.
const TILE_PX: f32 = 46.0;

impl EditorView {
    /// The Add sheet's 2D items: Some(done) when it was one of them.
    pub(super) fn add_2d(&mut self, item: &AddItem) -> Option<bool> {
        match item.id.as_str() {
            ADD_PHOTO => {
                self.twod.want_photo = Some(PictureFor::NewSprite);
                Some(true)
            }
            ADD_PICTURE => {
                self.choose_picture(PictureFor::NewSprite);
                Some(true)
            }
            ADD_TILEMAP => {
                self.choose_picture(PictureFor::NewTileMap);
                Some(true)
            }
            _ => None,
        }
    }

    /// OKAY_APP_EDITOR's 2D steps (screenshots and tries on a desktop): `starter` (the starter pictures written),
    /// `picture:FILE` (a sprite of it), `tilemap:FILE` (a tile map cut by its shape), `paint:X0,Y0,X1,Y1,TILE` (a box of
    /// tiles on the selected tile map, one stroke), `paintmode` (painting starts), `brush:fill|erase|box|pick|paint`,
    /// `tile:N`, `cursor:X,Y` (the brush's square on that cell), `pictures` / `tileset` (the panels), `cut:FILE` (how a tile
    /// set is cut), `animate:COLS,ROWS,FPS`
    /// (and its panel), `preview:SECONDS`, `layers` (Objects with the layers), `hide:LAYER`, `lock:LAYER`, `solid`, `fall`,
    /// `front`, `behind`, `flip`, `layer:N`, `at:X,Y` (the selection moved there), `bounds`, `snapstep:STEP`, `snap`, `all` (show everything), `zoom:FACTOR`.
    pub(super) fn try_step_2d(&mut self, what: &str, arg: &str) -> bool {
        let nums: Vec<f32> = arg.split(',').filter_map(|v| v.trim().parse().ok()).collect();
        match what {
            "starter" => {
                self.make_starter_pictures();
            }
            "picture" => {
                self.use_picture(arg, PictureFor::NewSprite);
            }
            "tilemap" => {
                let (c, r) = self.picture_size(arg).map_or((1, 1), |(w, h)| twod::guess_tiles(w, h));
                self.add_tilemap(Some(arg), c, r);
            }
            "paint" if nums.len() == 5 => {
                let Some(e) = self.engine.as_mut() else { return true };
                if e.tilemap_paint_begin(None).is_ok() {
                    let mut cells = Vec::new();
                    for y in nums[1].min(nums[3]) as i32..=nums[1].max(nums[3]) as i32 {
                        for x in nums[0].min(nums[2]) as i32..=nums[0].max(nums[2]) as i32 {
                            cells.push((x, y, nums[4] as i32));
                        }
                    }
                    let _ = e.tilemap_paint(&cells);
                    let _ = e.tilemap_paint_end(true);
                }
                let _ = self.reload();
                self.paint_refresh();
            }
            "turn" => {
                self.paint_turn(match arg {
                    "across" => Turn::FlipAcross,
                    "down" => Turn::FlipDown,
                    _ => Turn::Right,
                });
            }
            "movemap" if nums.len() == 2 => {
                let maps = self.tile_maps();
                if let Some((id, _, _)) = maps.get(nums[0] as usize) {
                    self.move_tile_map(&id.clone(), nums[1] as i32);
                }
            }
            "hidemap" => {
                let maps = self.tile_maps();
                if let Some((id, _, h)) = maps.get(arg.parse::<usize>().unwrap_or(0)) {
                    self.hide_tile_map(&id.clone(), !*h);
                }
            }
            // clip:NAME,ROW,FIRST,COUNT,FPS adds a clip; startclip:NAME chooses the one that plays first; clips opens the list
            "clip" => {
                let f: Vec<&str> = arg.split(',').collect();
                if f.len() == 5 {
                    let clip = twod::Clip {
                        name: f[0].to_string(),
                        row: f[1].parse().unwrap_or(0),
                        first: f[2].parse().unwrap_or(0),
                        count: f[3].parse().unwrap_or(0),
                        fps: f[4].parse().unwrap_or(8.0),
                        looped: true,
                    };
                    self.save_clip(None, &clip);
                }
            }
            "startclip" => {
                self.set_start_clip(if arg.is_empty() { None } else { Some(arg) });
            }
            "clips" => self.open_animation(),
            "paintmode" => {
                self.paint_start();
            }
            "brush" => {
                if let Some(p) = self.twod.paint.as_mut() {
                    p.brush = Brush::ALL.iter().copied().find(|b| b.label().eq_ignore_ascii_case(arg)).unwrap_or(Brush::Paint);
                }
            }
            "tile" => {
                if let Some(p) = self.twod.paint.as_mut() {
                    p.tile = arg.parse().unwrap_or(1);
                }
            }
            "cursor" if nums.len() == 2 => {
                if let Some(p) = self.twod.paint.as_mut() {
                    p.cursor = Some((nums[0] as i32, nums[1] as i32));
                }
            }
            "pictures" => self.choose_picture(PictureFor::NewSprite),
            "tileset" => self.choose_picture(PictureFor::NewTileMap),
            "cut" => {
                self.use_picture(arg, PictureFor::NewTileMap);
            }
            "animate" if nums.len() == 3 => {
                self.animate(nums[0] as i32, nums[1] as i32, 0, nums[2], true);
                self.open_animation();
            }
            "preview" => {
                let t = arg.parse::<f64>().unwrap_or(0.0);
                self.twod.preview_t0 = Some(self.last_now - t);
            }
            "layers" => {
                self.twod.layers_open = true;
                self.panel = Panel::Objects;
            }
            "hide" | "lock" => {
                let layer = if arg == "tiles" { TILE_MAPS.0 } else { arg.parse().unwrap_or(0) };
                let (h, l) = self.layer_flags(layer);
                self.set_layer_flags(layer, h || what == "hide", l || what == "lock");
            }
            "solid" => {
                self.make(ffi::OKAY_MAKE_SOLID);
            }
            "fall" => {
                self.make(ffi::OKAY_MAKE_FALL);
            }
            "front" => {
                self.order(true, false);
            }
            "behind" => {
                self.order(false, false);
            }
            "flip" => {
                self.flip(true);
            }
            "layer" => {
                self.set_layer(arg.parse().unwrap_or(0));
            }
            "at" if nums.len() == 2 => {
                if let Some(o) = self.inspected.clone() {
                    self.set_transform(0, [nums[0] as f64, nums[1] as f64, o.position[2]]);
                }
            }
            "bounds" => {
                self.camera_bounds(true);
            }
            "snapstep" => self.set_snap_step(arg.parse().unwrap_or(1.0)),
            "snap" => self.set_snap(arg != "off"),
            "all" => self.show_everything(),
            "zoom" => self.zoom(arg.parse().unwrap_or(1.0)),
            _ => return false,
        }
        true
    }
}

/// A small padlock drawn at (cx, cy), open or shut: a body and a shackle (lifted off one side when open).
fn lock_glyph(f: &mut Frame, cx: f32, cy: f32, s: f32, c: Rgba, shut: bool) {
    let (bw, bh) = (s * 0.8, s * 0.55);
    f.fill_rect(cx - bw * 0.5, cy - s * 0.05, bw, bh, c, 2.0);
    let lift = if shut { 0.0 } else { s * 0.18 };
    let (l, r, top, foot) = (cx - s * 0.24, cx + s * 0.24, cy - s * 0.5 - lift, cy - s * 0.05);
    let pts = [
        (l, foot),
        (l, top + s * 0.14),
        (l + s * 0.1, top),
        (r - s * 0.1, top),
        (r, top + s * 0.14),
        (r, if shut { foot } else { top + s * 0.3 }),
    ];
    for w in pts.windows(2) {
        f.line(w[0].0, w[0].1, w[1].0, w[1].1, c, 2.0);
    }
}

/// A row with a word at the left and − value + at the right: the new value when a button was tapped.
fn step_row(f: &mut Frame, k: Kit, id: &str, label: &str, value: i32, lo: i32, hi: i32) -> Option<i32> {
    let (x, y) = f.cursor();
    let h = 48.0;
    k.strong(f, x + 2.0, y + 14.0, label, k.l.text, text::BODY);
    let bw = 44.0;
    let right = x + k.col;
    let mut out = None;
    if k.button_at(
        f,
        &format!("{}-", id),
        right - bw * 2.0 - 56.0,
        y + 2.0,
        bw,
        44.0,
        "",
        Some(Icon::ChevronLeft),
        Variant::Secondary,
        value > lo,
    ) {
        out = Some((value - 1).max(lo));
    }
    let v = value.to_string();
    let vw = k.width(f, &v, text::HEADLINE);
    k.strong(f, right - bw - 28.0 - vw * 0.5, y + 13.0, &v, k.l.text, text::HEADLINE);
    if k.button_at(f, &format!("{}+", id), right - bw, y + 2.0, bw, 44.0, "", Some(Icon::ChevronRight), Variant::Secondary, value < hi) {
        out = Some((value + 1).min(hi));
    }
    f.reserve(k.col, h + space::XS);
    out
}

/// A row of choices across the column (segmented; two to a row when the words would not fit one row): the one tapped.
fn segments(f: &mut Frame, k: Kit, id: &str, items: &[&str], on: Option<usize>) -> Option<usize> {
    let (x, y) = f.cursor();
    let n = items.len().max(1);
    let one_row = (k.col - space::XS * (n as f32 - 1.0)) / n as f32;
    let fits = items.iter().all(|it| k.width(f, it, text::BODY - 1.0) + 16.0 <= one_row);
    let per = if fits { n } else { 2.min(n) };
    let w = (k.col - space::XS * (per as f32 - 1.0)) / per as f32;
    let mut out = None;
    for (i, it) in items.iter().enumerate() {
        let v = if on == Some(i) { Variant::Primary } else { Variant::Secondary };
        let (bx, by) = (x + (i % per) as f32 * (w + space::XS), y + (i / per) as f32 * (44.0 + space::XS));
        if k.button_at(f, &format!("{}{}", id, i), bx, by, w, 44.0, it, None, v, true) {
            out = Some(i);
        }
    }
    let rows = n.div_ceil(per) as f32;
    f.reserve(k.col, rows * 44.0 + (rows - 1.0) * space::XS + space::S);
    out
}

/// A switch row: its title, a line under it and the switch; the new value when tapped.
fn switch_line(f: &mut Frame, k: Kit, id: &str, title: &str, sub: &str, on: bool) -> Option<bool> {
    let (x, y) = f.cursor();
    let h = 58.0;
    let hit = k.hit(f, id, x, y, k.col, h);
    if hit.held {
        f.fill_rect(x, y, k.col, h, k.l.fill_pressed, radius::MEDIUM);
    }
    k.strong(f, x + 4.0, y + 9.0, title, k.l.text, text::BODY);
    f.draw_text(x + 4.0, y + 31.0, sub, k.l.dim, text::CAPTION);
    let (sw, sh) = (50.0, 30.0);
    let (sx, sy) = (x + k.col - sw - 4.0, y + (h - sh) * 0.5);
    f.fill_rect(sx, sy, sw, sh, if on { k.l.success } else { k.l.fill }, radius::PILL);
    f.fill_circle(if on { sx + sw - sh * 0.5 } else { sx + sh * 0.5 }, sy + sh * 0.5, sh * 0.5 - 3.0, Rgba::rgb(255, 255, 255));
    f.reserve(k.col, h + space::XS);
    hit.pressed.then_some(!on)
}

/// Part of a picture drawn into a box: the region (rx, ry, rw, rh) of a picture `iw` x `ih` pixels, scaled to fit (x, y, w, h).
#[allow(clippy::too_many_arguments)]
fn picture_part(f: &mut Frame, file: &str, iw: f32, ih: f32, reg: (f32, f32, f32, f32), x: f32, y: f32, w: f32, h: f32) {
    let (rx, ry, rw, rh) = reg;
    if rw <= 0.0 || rh <= 0.0 {
        return;
    }
    let k = (w / rw).min(h / rh);
    let (dw, dh) = (rw * k, rh * k);
    let (dx, dy) = (x + (w - dw) * 0.5, y + (h - dh) * 0.5);
    f.clipped(dx, dy, dw, dh, |f| {
        f.image(Picture::File(file), dx - rx * k, dy - ry * k, iw * k, ih * k, 0.0);
    });
}

impl App {
    /// Once a frame while the editor shows: the photo picker asked and answered, the animation preview's clock.
    pub(super) fn editor_2d_tick(&mut self, f: &mut Frame) {
        if let Some(purpose) = self.editor.twod.want_photo.take() {
            if f.pick_photo() {
                self.editor.twod.photo_for = Some(purpose);
            } else {
                // a desktop or a phone whose library the app cannot open: the project's pictures instead
                self.status = "This device's photo library can't be opened from the app. Choose a picture in the project instead.".into();
                self.editor.choose_picture(purpose);
            }
        }
        if let Some(purpose) = self.editor.twod.photo_for {
            if let Some(p) = f.picked_photo() {
                self.editor.twod.photo_for = None;
                if !p.is_empty() {
                    self.editor.use_picture(&p, purpose);
                }
            }
        }
        let now = self.now;
        if self.editor.twod.preview_t0.is_some() && !matches!(self.editor.twod.panel, Some(Panel2D::Animate { .. } | Panel2D::Clip { .. })) {
            self.editor.twod.preview_t0 = None; // the animation panel closed: the preview stops
            self.editor.preview_tick(now);
        } else if self.editor.twod.preview_t0.is_some() {
            self.editor.preview_tick(now);
        }
    }

    /// The paint strip's place over the bottom of the view (None when not painting).
    fn paint_strip(&self, v: R) -> Option<R> {
        self.editor.twod.paint.as_ref().map(|_| R::new(v.x, v.y + v.h - STRIP_H, v.w, STRIP_H))
    }

    /// While painting a tile map, one finger paints (a stroke from down to up); two fingers are left to slide and zoom (a
    /// stroke going is taken back). True when the finger was the painter's this frame.
    pub(super) fn editor_paint_takes(&mut self, f: &mut Frame, v: R, sx: f32, sy: f32, on_control: bool) -> bool {
        let Some(strip) = self.paint_strip(v) else { return false };
        let g = f.gesture();
        if g.pinch {
            if self.editor.twod.paint.as_ref().is_some_and(|p| p.stroke.is_some()) {
                self.editor.paint_cancel();
            }
            self.editor.twod.finger_down = true; // the finger left after a pinch does not start a stroke
            return false; // the view's own touch rules slide and zoom
        }
        let (px, py, down) = f.pointer();
        let inside = v.contains(px, py) && !on_control && !strip.contains(px, py);
        let (x, y) = ((px - v.x) * sx, (py - v.y) * sy);
        if inside && g.wheel != 0.0 {
            self.editor.zoom(1.15f32.powf(g.wheel));
        }
        let stroking = self.editor.twod.paint.as_ref().is_some_and(|p| p.stroke.is_some());
        let was = self.editor.twod.finger_down;
        self.editor.twod.finger_down = down;
        if down && !was && inside {
            self.editor.paint_down(x, y);
        } else if down && stroking {
            self.editor.paint_move(x, y);
        } else if !down && stroking {
            self.editor.paint_up();
            self.haptic(0);
        } else if !down && inside {
            // a mouse over the map: the brush's square follows it
            if let Some(e) = self.editor.engine.as_mut() {
                let object = self.editor.twod.paint.as_ref().map(|p| p.object.clone()).unwrap_or_default();
                let c = e.tilemap_cell_at(Some(&object), x, y);
                if let Some(p) = self.editor.twod.paint.as_mut() {
                    if p.cursor != c {
                        p.cursor = c;
                    }
                }
            }
        }
        true
    }

    /// Over the Scene view: the brush's square under the finger and the paint strip (tools, tiles, Done).
    pub(super) fn editor_2d_over_view(&mut self, f: &mut Frame, v: R, sx: f32, sy: f32) {
        let Some(strip) = self.paint_strip(v) else { return };
        let k = self.k;
        let l = k.l;
        // the brush's square (or the Box), in the picture's pixels
        if let Some(q) = self.editor.paint_cursor_quad() {
            let pt = |i: usize| (v.x + q[i * 2] / sx.max(1e-6), v.y + q[i * 2 + 1] / sy.max(1e-6));
            f.clipped(v.x, v.y, v.w, v.h - STRIP_H, |f| {
                for i in 0..4 {
                    let (a, b) = (pt(i), pt((i + 1) % 4));
                    f.line(a.0, a.1, b.0, b.1, Rgba::rgba(0, 0, 0, 160), 4.0);
                    f.line(a.0, a.1, b.0, b.1, Rgba::rgb(255, 255, 255), 2.0);
                }
            });
        }
        let Some(p) = self.editor.twod.paint.clone() else { return };
        f.fill_rect(strip.x, strip.y, strip.w, strip.h, Rgba::rgba(20, 22, 28, 225), 0.0);
        // the tools and Done
        let tools = Brush::ALL;
        let done_w = 76.0;
        let tw = ((strip.w - done_w - 24.0) / tools.len() as f32).min(72.0);
        let mut pick_brush = None;
        for (i, b) in tools.iter().enumerate() {
            let bx = strip.x + 8.0 + i as f32 * tw;
            let hit = k.hit(f, &format!("##brush{}", i), bx, strip.y + 6.0, tw - 4.0, 50.0);
            let on = p.brush == *b;
            if on || hit.held {
                f.fill_rect(bx, strip.y + 6.0, tw - 4.0, 50.0, if on { l.accent } else { Rgba::rgba(255, 255, 255, 40) }, radius::MEDIUM);
            }
            let ink = if on { l.on_accent } else { Rgba::rgb(240, 241, 245) };
            brush_glyph(f, *b, bx + (tw - 4.0) * 0.5, strip.y + 24.0, ink);
            let word = b.label();
            let ww = k.width(f, word, text::CAPTION);
            f.draw_text(bx + (tw - 4.0 - ww) * 0.5, strip.y + 38.0, word, ink, text::CAPTION);
            if hit.pressed {
                pick_brush = Some(*b);
            }
        }
        if k.button_at(
            f,
            "##paintdone",
            strip.x + strip.w - done_w - 8.0,
            strip.y + 10.0,
            done_w,
            42.0,
            "Done",
            None,
            Variant::Primary,
            true,
        ) {
            self.editor.paint_stop();
            self.haptic(0);
            return;
        }
        if let Some(b) = pick_brush {
            if let Some(pp) = self.editor.twod.paint.as_mut() {
                pp.brush = b;
            }
            self.status = b.tip().into();
            self.haptic(0);
        }
        // the tiles of the tile set (a page of them, with arrows when there are more)
        let n = (p.info.columns * p.info.rows).max(1);
        let ty = strip.y + 62.0;
        let per = (((strip.w - 16.0 - 2.0 * 40.0) / (TILE_PX + 6.0)).floor() as i32).max(1);
        let page = ((p.tile - 1).max(0) / per) * per;
        let file = self.editor.picture_file(&p.tileset);
        let size = if p.tileset.is_empty() { None } else { f.image_size(&file) };
        let mut chosen = None;
        if page > 0
            && k.icon_button(
                f,
                "##tprev",
                strip.x + 24.0,
                ty + TILE_PX * 0.5,
                40.0,
                Icon::ChevronLeft,
                Rgba::rgb(240, 241, 245),
                None,
                true,
            )
        {
            chosen = Some(page - per + 1);
        }
        for i in 0..per {
            let id = page + i + 1;
            if id > n {
                break;
            }
            let bx = strip.x + 48.0 + i as f32 * (TILE_PX + 6.0);
            let hit = k.hit(f, &format!("##tile{}", id), bx, ty, TILE_PX, TILE_PX);
            f.fill_rect(bx, ty, TILE_PX, TILE_PX, Rgba::rgba(255, 255, 255, 30), 6.0);
            match size {
                Some((iw, ih)) => {
                    if let Some(reg) = twod::tile_rect(iw, ih, p.info.columns, p.info.rows, id) {
                        picture_part(f, &file, iw as f32, ih as f32, reg, bx + 3.0, ty + 3.0, TILE_PX - 6.0, TILE_PX - 6.0);
                    }
                }
                None => {
                    let s = id.to_string();
                    let w = k.width(f, &s, text::BODY);
                    f.draw_text(bx + (TILE_PX - w) * 0.5, ty + 14.0, &s, Rgba::rgb(240, 241, 245), text::BODY);
                }
            }
            if p.tile == id {
                f.stroke_rect(bx - 2.0, ty - 2.0, TILE_PX + 4.0, TILE_PX + 4.0, l.accent, 8.0, 3.0);
            }
            if hit.pressed {
                chosen = Some(id);
            }
        }
        if page + per < n
            && k.icon_button(
                f,
                "##tnext",
                strip.x + strip.w - 24.0,
                ty + TILE_PX * 0.5,
                40.0,
                Icon::ChevronRight,
                Rgba::rgb(240, 241, 245),
                None,
                true,
            )
        {
            chosen = Some(page + per + 1);
        }
        if let Some(id) = chosen {
            if let Some(pp) = self.editor.twod.paint.as_mut() {
                pp.tile = id;
                if pp.brush == Brush::Erase || pp.brush == Brush::Pick {
                    pp.brush = Brush::Paint;
                }
            }
            self.haptic(0);
        }
        // turning and flipping the tile being painted (and what the Turn tool does when a placed tile is tapped)
        let by = ty + TILE_PX + 8.0;
        let bw = (strip.w - 16.0 - 2.0 * space::XS) / 3.0;
        let mut turned = None;
        for (i, t) in Turn::ALL.iter().enumerate() {
            let on = p.action == *t && p.brush == Brush::Turn;
            let v = if on { Variant::Primary } else { Variant::Secondary };
            if k.button_at(f, &format!("##turn{}", i), strip.x + 8.0 + i as f32 * (bw + space::XS), by, bw, 38.0, t.short(), None, v, true) {
                turned = Some(*t);
            }
        }
        if let Some(t) = turned {
            self.editor.paint_turn(t);
            self.status = format!("{}: {}.", t.label(), tilemap::turn_words(self.editor.twod.paint.as_ref().map_or(0, |pp| pp.turn)));
            self.haptic(0);
        }
        let now = self.editor.twod.paint.as_ref().map_or((p.tile, p.turn), |pp| (pp.tile, pp.turn));
        let caption = if p.brush == Brush::Turn {
            format!("Tap a tile in the map to {}.", Turn::ALL.iter().find(|t| **t == p.action).map_or("turn it", |t| match t {
                Turn::Right => "rotate it",
                Turn::FlipAcross => "flip it left to right",
                Turn::FlipDown => "flip it up to down",
            }))
        } else {
            format!("Painting with tile {}: {}", now.0, tilemap::turn_words(now.1).to_lowercase())
        };
        f.draw_text(strip.x + 12.0, by + 44.0, &caption, Rgba::rgb(200, 203, 212), text::CAPTION);
        // a hint over the map, while nothing was painted yet
        if p.grid.tiles.iter().all(|t| *t == 0) {
            let msg = "Draw with one finger. Two fingers move the view.";
            let mw = k.width(f, msg, text::BODY - 1.0) + 32.0;
            f.fill_rect(v.x + (v.w - mw) * 0.5, strip.y - 48.0, mw, 36.0, Rgba::rgba(20, 22, 28, 200), radius::PILL);
            f.draw_text(v.x + (v.w - mw) * 0.5 + 16.0, strip.y - 39.0, msg, Rgba::rgb(240, 241, 245), text::BODY - 1.0);
        }
    }

    /// The floating bar's 2D button for the selection: Paint for a tile map, In front for a sprite.
    pub(super) fn editor_2d_ctx(&self) -> Option<(Icon, &'static str)> {
        if !self.editor.is_2d || self.editor.twod.paint.is_some() {
            None
        } else if self.editor.selected_tilemap() {
            Some((Icon::Pencil, "Paint"))
        } else if self.editor.selected_sprite() {
            Some((Icon::ArrowUp, "In front"))
        } else {
            None
        }
    }
    pub(super) fn editor_2d_ctx_action(&mut self) {
        if self.editor.selected_tilemap() {
            self.editor.paint_start();
        } else {
            self.editor.order(true, false);
        }
    }

    /// Object Settings' 2D part, first: a sprite's picture, flip, layer and order, Solid and Falls, animation; a tile map's
    /// painting, size and Solid.
    pub(super) fn settings_2d(&mut self, f: &mut Frame, k: Kit) {
        let Some(o) = self.editor.inspected.clone() else { return };
        let l = k.l;
        if has_part(&o, "Tilemap") {
            k.section(f, "Tile map", None);
            if k.button(f, "##s2paint", "Paint tiles", Some(Icon::Pencil), Variant::Primary) {
                self.editor.paint_start();
                self.editor.panel = Panel::None;
            }
            let set = prop_text(&o, "Tilemap", "tileset");
            let shown = if set.is_empty() { "Coloured tiles (no tile set picture)".to_string() } else { format!("Tiles from {}", set) };
            f.draw_text(f.cursor().0 + 4.0, f.cursor().1, &shown, l.dim, text::CAPTION);
            f.reserve(k.col, 22.0);
            if let Some((w, h)) = self.editor.tilemap_size() {
                if let Some(nw) = step_row(f, k, "##s2mw", "Tiles across", w, 1, 1024) {
                    self.editor.tilemap_resize(nw, h);
                }
                if let Some(nh) = step_row(f, k, "##s2mh", "Tiles down", h, 1, 1024) {
                    self.editor.tilemap_resize(w, nh);
                }
            }
            let solid = has_part(&o, "TilemapCollider2D");
            if let Some(on) = switch_line(f, k, "##s2tsolid", "Solid", "Every tile is ground: things stand on it", solid) {
                self.editor.make(if on { ffi::OKAY_MAKE_SOLID } else { ffi::OKAY_MAKE_NOT_SOLID });
                self.haptic(0);
            }
            return;
        }
        if !has_part(&o, "SpriteRenderer") {
            return;
        }
        // the picture
        k.section(f, "Picture", None);
        let tex = prop_text(&o, "SpriteRenderer", "texture");
        let (x, y) = f.cursor();
        f.fill_rect(x, y, 64.0, 64.0, l.fill, radius::SMALL);
        if !tex.is_empty() {
            let file = self.editor.picture_file(&tex);
            if let Some((iw, ih)) = f.image_size(&file) {
                let (u0, v0) = uv(&o, "uvMin").unwrap_or((0.0, 0.0));
                let (u1, v1) = uv(&o, "uvMax").unwrap_or((1.0, 1.0));
                let reg = (u0 * iw as f32, v0 * ih as f32, (u1 - u0).abs() * iw as f32, (v1 - v0).abs() * ih as f32);
                picture_part(f, &file, iw as f32, ih as f32, reg, x + 4.0, y + 4.0, 56.0, 56.0);
            }
        } else {
            f.icon(Icon::Sprite, x + 32.0, y + 32.0, 26.0, l.dim);
        }
        let name = if tex.is_empty() { "No picture: a coloured box".to_string() } else { tex.rsplit('/').next().unwrap_or("").to_string() };
        let nw = k.col - 76.0;
        let fitted = crate::launcher_app::style::fit(&name, nw, |s| f.measure(s, text::BODY).0);
        k.strong(f, x + 76.0, y + 6.0, &fitted, l.text, text::BODY);
        let bw = (nw - space::S) * 0.5;
        if k.button_at(f, "##s2pic", x + 76.0, y + 28.0, bw, 36.0, "Change", None, Variant::Tonal, true) {
            self.editor.choose_picture(PictureFor::Sprite);
        }
        if k.button_at(f, "##s2photo", x + 76.0 + bw + space::S, y + 28.0, bw, 36.0, "Photo", Some(Icon::Camera), Variant::Secondary, true)
        {
            self.editor.twod.want_photo = Some(PictureFor::Sprite);
        }
        f.reserve(k.col, 64.0 + space::M);
        // flip
        k.label(f, "Flip");
        let (fx, fy) = (prop_bool(&o, "SpriteRenderer", "flipX"), prop_bool(&o, "SpriteRenderer", "flipY"));
        let on = match (fx, fy) {
            (true, _) => Some(0),
            (false, true) => Some(1),
            _ => None,
        };
        match segments(f, k, "##s2flip", &["Left–right", "Upside down"], on) {
            Some(0) => {
                self.editor.flip(true);
            }
            Some(_) => {
                self.editor.flip(false);
            }
            None => {}
        }
        // layer and order
        k.label(f, "Layer");
        let layer = self.editor.sprite_layer().unwrap_or(0);
        let names: Vec<&str> = LAYERS.iter().map(|l| l.1).collect();
        if let Some(i) = segments(f, k, "##s2layer", &names, LAYERS.iter().position(|l| l.0 == layer)) {
            self.editor.set_layer(LAYERS[i].0);
        }
        k.label(f, "In its layer");
        match segments(f, k, "##s2order", &["To the back", "Behind", "In front", "To the front"], None) {
            Some(0) => self.editor.order(false, true),
            Some(1) => self.editor.order(false, false),
            Some(2) => self.editor.order(true, false),
            Some(_) => self.editor.order(true, true),
            None => false,
        };
        // physics, in two plain switches
        let solid = o.parts.iter().any(|p| p.kind.ends_with("Collider2D"));
        // a choice reads as its name, or its number first ("0 Dynamic"): Dynamic is the first of Dynamic, Kinematic, Static
        let body = prop_text(&o, "Rigidbody2D", "bodyType");
        let falls = has_part(&o, "Rigidbody2D") && (body.contains("Dynamic") || body.trim_start().starts_with('0'));
        f.reserve(k.col, space::S);
        if let Some(on) = switch_line(f, k, "##s2solid", "Solid", "Things can't pass through it", solid || falls) {
            self.editor.make(if on { ffi::OKAY_MAKE_SOLID } else { ffi::OKAY_MAKE_NOT_SOLID });
            self.haptic(0);
        }
        if let Some(on) = switch_line(f, k, "##s2fall", "Falls", "Gravity pulls it down when you play", falls) {
            self.editor.make(if on { ffi::OKAY_MAKE_FALL } else { ffi::OKAY_MAKE_STILL });
            self.haptic(0);
        }
        // animation
        let anim = has_part(&o, "SpriteAnimator") && prop_num(&o, "SpriteAnimator", "atlasColumns").unwrap_or(0.0) > 0.0;
        let label = if anim {
            let frames =
                prop_num(&o, "SpriteAnimator", "atlasColumns").unwrap_or(1.0) * prop_num(&o, "SpriteAnimator", "atlasRows").unwrap_or(1.0);
            format!("Animation: {} frames", frames as i32)
        } else {
            "Animate (sprite sheet)".to_string()
        };
        f.reserve(k.col, space::XS);
        if k.button(f, "##s2anim", &label, Some(Icon::Play), Variant::Secondary) {
            self.editor.open_animation();
        }
    }

    /// Objects' layer list (2D): each layer's Show and Lock switches, and the tile maps'.
    pub(super) fn editor_layers_2d(&mut self, f: &mut Frame, k: Kit) {
        let l = k.l;
        let open = self.editor.twod.layers_open;
        let (x, y) = f.cursor();
        let hit = k.hit(f, "##layershead", x, y, k.col, 40.0);
        if open {
            f.line(x + 6.0, y + 17.0, x + 12.0, y + 23.0, l.dim, 2.0);
            f.line(x + 12.0, y + 23.0, x + 18.0, y + 17.0, l.dim, 2.0);
        } else {
            f.icon(Icon::ChevronRight, x + 12.0, y + 20.0, 14.0, l.dim);
        }
        k.strong(f, x + 28.0, y + 11.0, "Layers", l.text, text::BODY);
        f.draw_text(
            x + 28.0 + k.width(f, "Layers", text::BODY) + 8.0,
            y + 13.0,
            if open { "Show and lock" } else { "Tap to show" },
            l.dim,
            text::CAPTION,
        );
        f.reserve(k.col, 40.0);
        if hit.pressed {
            self.editor.twod.layers_open = !open;
        }
        if !open {
            return;
        }
        let rows: Vec<(i32, &str)> = std::iter::once(TILE_MAPS).chain(LAYERS.iter().rev().copied()).collect();
        for (layer, name) in rows {
            let (x, y) = f.cursor();
            let (hidden, locked) = self.editor.layer_flags(layer);
            f.fill_rect(x, y, k.col, 42.0, l.card, radius::SMALL);
            k.strong(f, x + 12.0, y + 12.0, name, if hidden { l.faint } else { l.text }, text::BODY - 1.0);
            let ex = x + k.col - 64.0;
            if k.icon_button(
                f,
                &format!("##lhide{}", layer),
                ex,
                y + 21.0,
                40.0,
                if hidden { Icon::EyeOff } else { Icon::Eye },
                if hidden { l.faint } else { l.text },
                None,
                true,
            ) {
                self.editor.set_layer_flags(layer, !hidden, locked);
                self.haptic(0);
            }
            let lx = x + k.col - 22.0;
            let lh = k.hit(f, &format!("##llock{}", layer), lx - 20.0, y + 1.0, 40.0, 40.0);
            if lh.held {
                f.fill_circle(lx, y + 21.0, 19.0, l.fill_pressed);
            }
            lock_glyph(f, lx, y + 22.0, 16.0, if locked { l.warning } else { l.faint }, locked);
            if lh.pressed {
                self.editor.set_layer_flags(layer, hidden, !locked);
                self.status = if locked {
                    format!("{} can be tapped again.", name)
                } else {
                    format!("{} is locked: its objects can't be tapped.", name)
                };
                self.haptic(0);
            }
            f.reserve(k.col, 46.0);
        }
        f.reserve(k.col, space::S);
        // the tile maps one by one: drawn in this order (front first), each moved back or forward and shown or hidden here
        let maps = self.editor.tile_maps();
        if !maps.is_empty() {
            let (x, y) = f.cursor();
            k.strong(f, x + 4.0, y, "Tile maps, front first", l.text, text::BODY - 1.0);
            f.reserve(k.col, 26.0);
            let n = maps.len();
            for (at, (id, name, hidden)) in maps.iter().enumerate().rev() {
                let (x, y) = f.cursor();
                f.fill_rect(x, y, k.col, 42.0, l.card, radius::SMALL);
                let shown = crate::launcher_app::style::fit(name, k.col - 150.0, |s| f.measure(s, text::BODY - 1.0).0);
                k.strong(f, x + 12.0, y + 12.0, &shown, if *hidden { l.faint } else { l.text }, text::BODY - 1.0);
                let can_front = twod::map_move_target(n, at, 1).is_some();
                let can_back = twod::map_move_target(n, at, -1).is_some();
                let cy = y + 21.0;
                if k.icon_button(f, &format!("##mfront{}", at), x + k.col - 116.0, cy, 40.0, Icon::ArrowUp, if can_front { l.text } else { l.faint }, None, can_front) {
                    self.editor.move_tile_map(id, 1);
                    self.haptic(0);
                }
                if k.icon_button(f, &format!("##mback{}", at), x + k.col - 70.0, cy, 40.0, Icon::ArrowDown, if can_back { l.text } else { l.faint }, None, can_back) {
                    self.editor.move_tile_map(id, -1);
                    self.haptic(0);
                }
                if k.icon_button(
                    f,
                    &format!("##mhide{}", at),
                    x + k.col - 24.0,
                    cy,
                    40.0,
                    if *hidden { Icon::EyeOff } else { Icon::Eye },
                    if *hidden { l.faint } else { l.text },
                    None,
                    true,
                ) {
                    self.editor.hide_tile_map(id, !*hidden);
                    self.status = if *hidden { format!("{} is shown again.", name) } else { format!("{} is hidden here; the game still shows it.", name) };
                    self.haptic(0);
                }
                f.reserve(k.col, 46.0);
            }
            f.reserve(k.col, space::S);
        }
    }

    /// The More sheet's 2D rows: the snap step and the camera kept inside the level. True when the sheet should close.
    pub(super) fn more_sheet_2d(&mut self, f: &mut Frame, k: Kit) -> bool {
        if !self.editor.is_2d {
            return false;
        }
        let mut close = false;
        let step = self.editor.snap_step();
        let name = twod::snap_name(step);
        if sheet_row(f, k, "##mosnapstep", Sym::G(super::glyph::Glyph::Grid), "Snap step", Some(&name), false, true) {
            self.editor.set_snap_step(twod::next_snap(step));
            if !self.editor.snap {
                self.editor.set_snap(true);
            }
        }
        let bounded = self.editor.camera_bounded();
        if sheet_row(
            f,
            k,
            "##mobounds",
            Sym::I(Icon::Camera),
            "Keep the camera inside the level",
            Some(if bounded { "On" } else { "Off" }),
            false,
            true,
        ) {
            self.editor.camera_bounds(!bounded);
            close = true;
        }
        close
    }

    /// A 2D panel over the whole editor (the pictures, a tile set's cut, the animation): drawn last, everything under it inert.
    pub(super) fn editor_2d_panel(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32) {
        let Some(panel) = self.editor.twod.panel.clone() else { return };
        let l = self.k.l;
        f.fill_rect(x, y, w, h, l.scrim, 0.0);
        let pw = w.min(640.0);
        let ph = (h * 0.72).min(620.0);
        let (px, py) = (x + (w - pw) * 0.5, y + h - ph);
        f.fill_rect(px, py, pw, ph + 20.0, l.elevated, radius::LARGE);
        let pad = 16.0;
        let k = self.k.with_col(pw - 2.0 * pad);
        let title = match &panel {
            Panel2D::Pictures(PictureFor::NewTileMap, _) => "Choose a tile set",
            Panel2D::Pictures(..) => "Choose a picture",
            Panel2D::TileSet { .. } => "Cut it into tiles",
            Panel2D::Animate { .. } => "Animation",
            Panel2D::Clip { index: Some(_), .. } => "Animation clip",
            Panel2D::Clip { .. } => "New animation clip",
        };
        k.strong(f, px + pad, py + 18.0, title, l.text, text::HEADLINE);
        if k.icon_button(f, "##p2close", px + pw - 30.0, py + 28.0, 40.0, Icon::Close, l.dim, Some(l.fill), true) {
            self.editor.twod.panel = None;
            return;
        }
        let child_pad = self.child_pad;
        f.set_cursor(px + pad - child_pad, py + 56.0);
        let mut close = false;
        f.scroll("##panel2d", k.col + 2.0 * child_pad, ph - 64.0, |f| {
            close = match panel {
                Panel2D::Pictures(purpose, list) => self.pictures_body(f, k, purpose, &list),
                Panel2D::TileSet { path, cols, rows } => self.tileset_body(f, k, &path, cols, rows),
                Panel2D::Animate { cols, rows, count, fps, looped } => self.animate_body(f, k, cols, rows, count, fps, looped),
                Panel2D::Clip { index, clip } => self.clip_body(f, k, index, clip),
            };
            f.reserve(k.col, space::XXL);
        });
        if close {
            self.editor.twod.panel = None;
        }
        self.editor_said();
    }

    fn pictures_body(&mut self, f: &mut Frame, k: Kit, purpose: PictureFor, list: &[String]) -> bool {
        let l = k.l;
        if purpose != PictureFor::NewTileMap && k.button(f, "##p2phone", "From my photos", Some(Icon::Camera), Variant::Tonal) {
            self.editor.twod.want_photo = Some(purpose);
            return true;
        }
        if list.is_empty() {
            k.note(
                f,
                Icon::Info,
                l.info,
                "No pictures in this project yet. Make the starter pictures to try it out, or add your own photos.",
            );
        }
        let have_starters = list.iter().any(|p| p == "Assets/Pictures/Starter Tiles.png");
        if !have_starters && k.button(f, "##p2starter", "Make starter pictures (tiles and a hero)", Some(Icon::Sparkle), Variant::Secondary)
        {
            self.editor.make_starter_pictures();
            return false;
        }
        if purpose == PictureFor::NewTileMap {
            f.draw_text(
                f.cursor().0 + 4.0,
                f.cursor().1,
                "A tile set is one picture with the tiles side by side.",
                l.dim,
                text::CAPTION + 0.5,
            );
            f.reserve(k.col, 22.0);
        }
        let cols = ((k.col / 110.0).floor() as usize).max(3);
        let tw = (k.col - space::S * (cols as f32 - 1.0)) / cols as f32;
        let th = tw + 26.0;
        let (x0, y0) = f.cursor();
        let mut chosen = None;
        for (i, p) in list.iter().enumerate() {
            let (cx, cy) = (x0 + (i % cols) as f32 * (tw + space::S), y0 + (i / cols) as f32 * (th + space::S));
            let hit = k.hit(f, &format!("##p2pic{}", i), cx, cy, tw, th);
            k.card(f, cx, cy, tw, th, hit.held);
            let file = self.editor.picture_file(p);
            if let Some((iw, ih)) = f.image_size(&file) {
                picture_part(f, &file, iw as f32, ih as f32, (0.0, 0.0, iw as f32, ih as f32), cx + 6.0, cy + 6.0, tw - 12.0, tw - 12.0);
            }
            let name = p.rsplit('/').next().unwrap_or(p);
            let fitted = crate::launcher_app::style::fit(name, tw - 8.0, |s| f.measure(s, text::CAPTION).0);
            let nw = k.width(f, &fitted, text::CAPTION);
            f.draw_text(cx + (tw - nw) * 0.5, cy + tw + 4.0, &fitted, l.text, text::CAPTION);
            if hit.pressed {
                chosen = Some(p.clone());
            }
        }
        f.reserve(k.col, list.len().div_ceil(cols) as f32 * (th + space::S));
        if let Some(p) = chosen {
            self.haptic(0);
            self.editor.twod.panel = None;
            self.editor.use_picture(&p, purpose); // a tile set opens its cutting panel
            return false;
        }
        false
    }

    fn tileset_body(&mut self, f: &mut Frame, k: Kit, path: &str, cols: i32, rows: i32) -> bool {
        let l = k.l;
        let file = self.editor.picture_file(path);
        let size = f.image_size(&file);
        let (x, y) = f.cursor();
        let bh = (k.col * 0.5).min(220.0);
        f.fill_rect(x, y, k.col, bh, l.fill, radius::SMALL);
        if let Some((iw, ih)) = size {
            let s = ((k.col - 16.0) / iw as f32).min((bh - 16.0) / ih as f32);
            let (dw, dh) = (iw as f32 * s, ih as f32 * s);
            let (dx, dy) = (x + (k.col - dw) * 0.5, y + (bh - dh) * 0.5);
            f.image(Picture::File(&file), dx, dy, dw, dh, 0.0);
            for c in 0..=cols {
                let gx = dx + dw * c as f32 / cols.max(1) as f32;
                f.line(gx, dy, gx, dy + dh, l.accent, 1.5);
            }
            for r in 0..=rows {
                let gy = dy + dh * r as f32 / rows.max(1) as f32;
                f.line(dx, gy, dx + dw, gy, l.accent, 1.5);
            }
        }
        f.reserve(k.col, bh + space::S);
        if let Some((iw, ih)) = size {
            let msg = format!("{} tiles, each {} x {} pixels", cols * rows, iw / cols.max(1), ih / rows.max(1));
            f.draw_text(x + 4.0, f.cursor().1, &msg, l.dim, text::CAPTION + 0.5);
            f.reserve(k.col, 24.0);
        }
        let mut next = (cols, rows);
        if let Some(c) = step_row(f, k, "##p2cols", "Tiles across", cols, 1, 256) {
            next.0 = c;
        }
        if let Some(r) = step_row(f, k, "##p2rows", "Tiles down", rows, 1, 256) {
            next.1 = r;
        }
        if next != (cols, rows) {
            self.editor.twod.panel = Some(Panel2D::TileSet { path: path.to_string(), cols: next.0, rows: next.1 });
        }
        f.reserve(k.col, space::S);
        if k.button(f, "##p2make", "Make the tile map", Some(Icon::Check), Variant::Primary) {
            self.editor.twod.panel = None;
            self.editor.add_tilemap(Some(path), next.0, next.1);
            self.editor.panel = Panel::None;
            self.haptic(0);
            return false;
        }
        false
    }

    /// One named clip: its name, which row of the sheet, the first frame, how many, the speed, loop; a live preview.
    fn clip_body(&mut self, f: &mut Frame, k: Kit, index: Option<usize>, clip: twod::Clip) -> bool {
        let l = k.l;
        let Some(o) = self.editor.inspected.clone() else { return true };
        let (cols, rows) = self.editor.sheet_frames();
        let file = self.editor.picture_file(&prop_text(&o, "SpriteRenderer", "texture"));
        // the preview: this clip alone
        let (x, y) = f.cursor();
        let bh = 120.0;
        f.fill_rect(x, y, k.col, bh, l.fill, radius::SMALL);
        let n = twod::clip_frames(&clip, cols);
        let t = self.editor.twod.preview_t0.map_or(0.0, |t0| (self.now - t0).max(0.0));
        let at = if clip.fps > 0.0 {
            let i = (t * clip.fps as f64) as i32;
            if clip.looped {
                i % n
            } else {
                i.min(n - 1)
            }
        } else {
            0
        };
        if let Some((iw, ih)) = f.image_size(&file) {
            let frame = clip.row.clamp(0, rows - 1) * cols + clip.first.clamp(0, cols - 1) + at;
            if let Some(reg) = twod::tile_rect(iw, ih, cols, rows, frame + 1) {
                picture_part(f, &file, iw as f32, ih as f32, reg, x + 8.0, y + 8.0, bh - 16.0, bh - 16.0);
            }
            f.draw_text(x + bh + 4.0, y + 12.0, &twod::clip_summary(&clip, cols), l.dim, text::CAPTION + 0.5);
            f.draw_text(x + bh + 4.0, y + 34.0, &format!("Showing frame {} of {}", at + 1, n), l.dim, text::CAPTION + 0.5);
        }
        f.reserve(k.col, bh + space::S);
        k.label(f, "Name");
        let tb = self.editor.fields.entry("clipname".into()).or_insert_with(|| crate::ui::TextBox::with(64, &clip.name));
        f.next_width(k.col);
        f.input("##clipname", "run, jump, idle ...", tb, false);
        f.reserve(k.col, space::XS);
        let ideas: Vec<&str> = twod::CLIP_NAME_IDEAS.to_vec();
        if let Some(i) = segments(f, k, "##clipidea", &ideas, None) {
            if let Some(tb) = self.editor.fields.get_mut("clipname") {
                tb.set(ideas[i]);
            }
        }
        let mut next = clip.clone();
        if let Some(v) = step_row(f, k, "##cprow", "Row of the sheet", clip.row + 1, 1, rows) {
            next.row = v - 1;
        }
        if let Some(v) = step_row(f, k, "##cpfirst", "First frame", clip.first + 1, 1, cols) {
            next.first = v - 1;
        }
        if let Some(v) = step_row(f, k, "##cpcount", "Frames (0 = to the end)", clip.count, 0, cols - clip.first.clamp(0, cols - 1)) {
            next.count = v;
        }
        if let Some(v) = step_row(f, k, "##cpfps", "Frames a second", clip.fps.round() as i32, 1, 60) {
            next.fps = v as f32;
        }
        if let Some(on) = switch_line(f, k, "##cploop", "Loop", "Start again after the last frame", clip.looped) {
            next.looped = on;
        }
        let next = twod::clip_fitted(&next, cols, rows);
        if next.row != clip.row || next.first != clip.first || next.count != clip.count || next.fps != clip.fps || next.looped != clip.looped {
            let next = twod::Clip { name: clip.name.clone(), ..next };
            self.editor.twod.panel = Some(Panel2D::Clip { index, clip: next });
        }
        f.reserve(k.col, space::S);
        if k.button(f, "##cpsave", "Save the clip", Some(Icon::Check), Variant::Primary) {
            let name = self.editor.fields.get("clipname").map(|t| t.text()).unwrap_or_default();
            let want = match self.editor.twod.panel.clone() {
                Some(Panel2D::Clip { clip, .. }) => twod::Clip { name, ..clip },
                _ => twod::Clip { name, ..clip.clone() },
            };
            if self.editor.save_clip(index, &want) {
                self.editor.open_animation();
            }
        }
        if let Some(i) = index {
            if k.button(f, "##cpdel", "Delete the clip", Some(Icon::Trash), Variant::Secondary) {
                self.editor.delete_clip(i);
                self.editor.open_animation();
            }
        }
        if k.button(f, "##cpback", "Back", None, Variant::Secondary) {
            self.editor.open_animation();
        }
        false
    }

    #[allow(clippy::too_many_arguments)]
    fn animate_body(&mut self, f: &mut Frame, k: Kit, cols: i32, rows: i32, count: i32, fps: f32, looped: bool) -> bool {
        let l = k.l;
        let Some(o) = self.editor.inspected.clone() else { return true };
        let tex = prop_text(&o, "SpriteRenderer", "texture");
        let file = self.editor.picture_file(&tex);
        // the preview: the frame now, big, and the whole sheet with that frame marked
        let (x, y) = f.cursor();
        let bh = 150.0;
        f.fill_rect(x, y, k.col, bh, l.fill, radius::SMALL);
        let total = (cols.max(1) * rows.max(1)).max(1);
        let used = if count > 0 { count.min(total) } else { total };
        let t = self.editor.twod.preview_t0.map_or(0.0, |t0| (self.now - t0).max(0.0));
        let frame = if fps > 0.0 {
            let n = (t * fps as f64) as i32;
            if looped {
                n % used
            } else {
                n.min(used - 1)
            }
        } else {
            0
        };
        if let Some((iw, ih)) = f.image_size(&file) {
            let reg = twod::tile_rect(iw, ih, cols, rows, frame + 1).unwrap_or((0.0, 0.0, iw as f32, ih as f32));
            picture_part(f, &file, iw as f32, ih as f32, reg, x + 8.0, y + 8.0, bh - 16.0, bh - 16.0);
            let sw = k.col - bh - 8.0;
            let s = (sw / iw as f32).min((bh - 40.0) / ih as f32);
            let (dx, dy) = (x + bh, y + 12.0);
            f.image(Picture::File(&file), dx, dy, iw as f32 * s, ih as f32 * s, 0.0);
            if let Some((rx, ry, rw, rh)) = twod::tile_rect(iw, ih, cols, rows, frame + 1) {
                f.stroke_rect(dx + rx * s, dy + ry * s, rw * s, rh * s, l.accent, 2.0, 2.0);
            }
            f.draw_text(dx, y + bh - 26.0, &format!("Frame {} of {}", frame + 1, used), l.dim, text::CAPTION + 0.5);
        }
        f.reserve(k.col, bh + space::S);
        let mut next = (cols, rows, count, fps, looped);
        if let Some(v) = step_row(f, k, "##a2cols", "Frames across", cols, 1, 64) {
            next.0 = v;
        }
        if let Some(v) = step_row(f, k, "##a2rows", "Rows of frames", rows, 1, 64) {
            next.1 = v;
        }
        if let Some(v) = step_row(f, k, "##a2count", "Frames used (0 = all)", count, 0, next.0 * next.1) {
            next.2 = v;
        }
        if let Some(v) = step_row(f, k, "##a2fps", "Frames a second", fps.round() as i32, 1, 60) {
            next.3 = v as f32;
        }
        if let Some(on) = switch_line(f, k, "##a2loop", "Loop", "Start again after the last frame", looped) {
            next.4 = on;
        }
        // a change is applied at once (one undo step), the preview shows it
        if (next != (cols, rows, count, fps, looped) || !has_part(&o, "SpriteAnimator"))
            && self.editor.animate(next.0, next.1, next.2, next.3, next.4)
        {
            self.editor.twod.panel = Some(Panel2D::Animate { cols: next.0, rows: next.1, count: next.2, fps: next.3, looped: next.4 });
        }
        // named animations: parts of the sheet with a name, so Logic and scripts can play "run" or "jump"
        if has_part(&o, "SpriteAnimator") {
            k.section(f, "Named animations", None);
            f.draw_text(
                f.cursor().0 + 4.0,
                f.cursor().1,
                "Name a row of frames (idle, run, jump). Logic and scripts play one by its name.",
                l.dim,
                text::CAPTION,
            );
            f.reserve(k.col, 22.0);
            let clips = self.editor.clips_now();
            for (i, c) in clips.list.iter().enumerate() {
                let (cx, cy) = f.cursor();
                let hit = k.hit(f, &format!("##a2clip{}", i), cx, cy, k.col, 56.0);
                k.card(f, cx, cy, k.col, 56.0, hit.held);
                k.strong(f, cx + 12.0, cy + 8.0, &c.name, l.text, text::BODY);
                f.draw_text(cx + 12.0, cy + 31.0, &twod::clip_summary(c, cols), l.dim, text::CAPTION);
                if clips.start == c.name {
                    let w = k.width(f, "Plays first", text::CAPTION) + 16.0;
                    f.fill_rect(cx + k.col - w - 10.0, cy + 18.0, w, 22.0, l.accent, radius::PILL);
                    f.draw_text(cx + k.col - w - 2.0, cy + 22.0, "Plays first", l.on_accent, text::CAPTION);
                }
                f.reserve(k.col, 56.0 + space::XS);
                if hit.pressed {
                    self.editor.open_clip(Some(i));
                }
            }
            if clips.list.is_empty() {
                f.draw_text(f.cursor().0 + 4.0, f.cursor().1, "No clips yet: the whole sheet plays.", l.faint, text::CAPTION + 0.5);
                f.reserve(k.col, 24.0);
            }
            if k.button(f, "##a2addclip", "Add a clip", Some(Icon::Plus), Variant::Tonal) {
                self.editor.open_clip(None);
            }
            if !clips.list.is_empty() {
                k.label(f, "Plays when the game starts");
                let mut names: Vec<&str> = vec!["Whole sheet"];
                names.extend(clips.names());
                let on = if clips.start.is_empty() { Some(0) } else { clips.list.iter().position(|c| c.name == clips.start).map(|i| i + 1) };
                if let Some(i) = segments(f, k, "##a2start", &names, on) {
                    self.editor.set_start_clip(if i == 0 { None } else { Some(clips.list[i - 1].name.as_str()) });
                }
            }
        }
        f.reserve(k.col, space::S);
        if k.button(f, "##a2stop", "Stop animating", None, Variant::Secondary) {
            self.editor.animate(0, 1, 0, next.3, next.4);
            return true;
        }
        k.button(f, "##a2done", "Done", Some(Icon::Check), Variant::Primary)
    }
}

/// A corner of the sprite's picture region ("uvMin" / "uvMax", 0..1 of the picture), from Object Settings' numbers.
fn uv(o: &super::fields::Inspected, name: &str) -> Option<(f32, f32)> {
    match twod::prop(o, "SpriteRenderer", name)? {
        super::fields::Value::Numbers(v) if v.len() >= 2 => Some((v[0] as f32, v[1] as f32)),
        _ => None,
    }
}

/// A brush tool's small picture.
fn brush_glyph(f: &mut Frame, b: Brush, cx: f32, cy: f32, c: Rgba) {
    match b {
        Brush::Paint => f.icon(Icon::Pencil, cx, cy, 20.0, c),
        Brush::Erase => {
            f.stroke_rect(cx - 9.0, cy - 6.0, 18.0, 12.0, c, 3.0, 2.0);
            f.line(cx - 2.0, cy - 6.0, cx - 2.0, cy + 6.0, c, 2.0);
        }
        Brush::Fill => {
            f.stroke_rect(cx - 8.0, cy - 5.0, 14.0, 12.0, c, 2.0, 2.0);
            f.line(cx - 8.0, cy - 5.0, cx - 2.0, cy - 10.0, c, 2.0);
            f.fill_circle(cx + 9.0, cy + 6.0, 3.0, c);
        }
        Brush::Rect => {
            f.stroke_rect(cx - 9.0, cy - 7.0, 18.0, 14.0, c, 2.0, 2.0);
            f.fill_rect(cx - 5.0, cy - 3.0, 10.0, 6.0, c, 1.0);
        }
        Brush::Pick => {
            f.line(cx - 7.0, cy + 7.0, cx + 4.0, cy - 4.0, c, 3.0);
            f.fill_circle(cx + 6.0, cy - 6.0, 4.0, c);
        }
        Brush::Turn => f.icon(Icon::Refresh, cx, cy, 20.0, c),
    }
}
