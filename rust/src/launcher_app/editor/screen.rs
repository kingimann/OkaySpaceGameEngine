//! The Editor section's drawing: the touch editor over the whole page while a project is open. At the top a plain bar (Back to
//! the projects, the project's name and whether it is saved, Save when there is unsaved work, Play); the Scene view with the
//! selected object's buttons floating above it (Logic, Duplicate, Delete, Settings or Drop, Focus), a view menu (look from the front,
//! the side, the top, or at everything) and a few words when the scene is empty or nothing is picked; at the bottom, in a
//! thumb's reach, the toolbar of big buttons with words (Add, Objects, Move, Rotate, Size, Undo, More); Objects and Object
//! Settings as a phone's panel above it or a tablet's side columns; a note with Undo after an add or a delete; the first-time
//! tips; Play with on-screen controls and a Stop in reach; the Add sheet as a grid of drawn pictures; the More sheet; the
//! picker list. Made of the app's own widgets ([`crate::launcher_app::kit`]) and the editor's drawn pictures ([`super::glyph`]);
//! every button is one call of [`super::EditorView`]. The owner's editor words (docs/design/editor_redesign.md): Object,
//! Objects, Object Settings, Part, Object Template, Position, Rotation & Size.

use super::glyph::{self, Glyph};
use super::guide::{TipArt, TIPS, TIPS_SEEN_KEY};
use super::layout::{self, Panel, R};
use super::{AddItem, Side, Tool};
use crate::launcher_app::chrome::{split, Sheet};
use crate::launcher_app::kit::{Kit, Variant};
use crate::launcher_app::nav::Section;
use crate::launcher_app::style::{self, radius, space, text, BUTTON_H};
use crate::launcher_app::App;
use crate::{ffi, json_string, Frame, Icon, Rgba, TextBox};
use std::path::PathBuf;

/// An object kind's colour in Objects and the Add sheet.
pub(super) fn kind_color(i: Icon, l: &style::Look) -> Rgba {
    match i {
        Icon::Camera => l.info,
        Icon::Light => l.warning,
        Icon::Cube | Icon::Sphere => l.accent,
        Icon::Sprite => l.success,
        Icon::Audio => Rgba::rgb(232, 120, 72),
        Icon::Text => Rgba::rgb(150, 110, 230),
        Icon::Folder => Rgba::rgb(120, 128, 146),
        _ => Rgba::rgb(96, 100, 112),
    }
}

/// The axes' colours (X red, Y green, Z blue, as the desktop editor's handles).
pub(super) fn axis_color(a: usize) -> Rgba {
    match a {
        0 => Rgba::rgb(235, 82, 82),
        1 => Rgba::rgb(110, 205, 90),
        _ => Rgba::rgb(78, 140, 245),
    }
}

/// The dark see-through fill of the buttons drawn over the Scene view, and their ink.
const ON_VIEW: Rgba = Rgba::rgba(20, 22, 28, 200);
const ON_VIEW_INK: Rgba = Rgba::rgb(240, 241, 245);

/// The Add sheet's groups in order, with the titles a beginner reads (object.kinds' group names; "Character / Player" and the
/// project's Object Templates go together as "Characters & Players").
const GROUP_ORDER: [&str; 13] = [
    "Shapes",
    "Characters & Players",
    "Sprites",
    "Lights",
    "Camera",
    "Empty",
    "More shapes",
    "Nature",
    "Props",
    "Structures",
    "Land and water",
    "Audio",
    "Effects",
];
/// How many rows of shapes show first; the rest are under "More shapes", after the lights and the camera.
const FIRST_SHAPE_ROWS: usize = 2;

/// The group an Add item shows under.
fn add_group(item: &AddItem) -> &str {
    match item.group.as_str() {
        "Object Templates" | "Character / Player" | "Characters" => "Characters & Players",
        g => g,
    }
}

/// The keys an on-screen control holds while playing (both the letter and the arrow, as games read either).
const CONTROLS: [(&str, [&str; 2]); 5] =
    [("Up", ["w", "up"]), ("Left", ["a", "left"]), ("Down", ["s", "down"]), ("Right", ["d", "right"]), ("Jump", ["space", "space"])];

/// A toolbar button.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Bar {
    Add,
    Objects,
    Tool(Tool),
    Undo,
    Redo,
    More,
}

/// What a phone's toolbar holds (left to right; Add first, under the thumb), and a tablet's (Objects are always shown there,
/// so Redo takes their place).
fn toolbar_items(split: bool) -> [Bar; 7] {
    let second = if split { Bar::Redo } else { Bar::Objects };
    [Bar::Add, second, Bar::Tool(Tool::Move), Bar::Tool(Tool::Rotate), Bar::Tool(Tool::Size), Bar::Undo, Bar::More]
}

/// A button's symbol: one of the app's icons or one of the editor's drawn glyphs.
#[derive(Clone, Copy)]
pub(super) enum Sym {
    I(Icon),
    G(Glyph),
}

fn draw_sym(f: &mut Frame, s: Sym, cx: f32, cy: f32, size: f32, c: Rgba) {
    match s {
        Sym::I(i) => f.icon(i, cx, cy, size, c),
        Sym::G(g) => glyph::glyph(f, g, cx, cy, size * 0.92, c),
    }
}

/// The selected object's floating buttons: what each does, its symbol and its word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Ctx {
    /// The object's Visual Script (logic.rs).
    Logic,
    Duplicate,
    Delete,
    Settings,
    Focus,
    Drop,
    /// 2D: Paint for a tile map, In front for a sprite (twod_screen.rs).
    TwoD,
}

fn ctx_items(split: bool, is_2d: bool) -> Vec<Ctx> {
    let mut v = vec![Ctx::Logic, Ctx::Duplicate, Ctx::Delete];
    if !split {
        v.push(Ctx::Settings); // a tablet shows Object Settings all the time
    }
    v.push(Ctx::Focus);
    if !is_2d && split {
        v.push(Ctx::Drop); // a phone has room for five: Drop to the ground is in More there
    }
    v
}

fn ctx_face(c: Ctx) -> (Sym, &'static str) {
    match c {
        Ctx::Logic => (Sym::I(Icon::Sparkle), "Logic"),
        Ctx::Duplicate => (Sym::G(Glyph::Duplicate), "Duplicate"),
        Ctx::Delete => (Sym::I(Icon::Trash), "Delete"),
        Ctx::Settings => (Sym::I(Icon::Gear), "Settings"),
        Ctx::Focus => (Sym::G(Glyph::Focus), "Focus"),
        Ctx::Drop => (Sym::G(Glyph::Drop), "Drop"),
        Ctx::TwoD => (Sym::I(Icon::ArrowUp), "In front"),
    }
}

/// Each floating button's size: a finger's width and room for its word.
const CTX_W: f32 = 62.0;
const CTX_H: f32 = 56.0;

impl App {
    /// The editor fills the page: the Editor section's first page with a project open.
    pub(in crate::launcher_app) fn editor_takes_page(&self) -> bool {
        self.nav.section == Section::Create && self.nav.page() == crate::launcher_app::nav::Page::Main && self.editor.is_open()
    }

    /// What the editor said after an action, as a toast.
    pub(super) fn editor_said(&mut self) {
        if !self.editor.message.is_empty() {
            self.status = std::mem::take(&mut self.editor.message);
        }
    }

    /// Where recovery copies go: <data>/Recovery (beside the launcher's own files).
    fn recovery_dir(&self) -> PathBuf {
        self.launcher.data_dir().join("Recovery")
    }

    /// Open a project in the editor (None = an empty scene) and show the Editor. The one open before is left (its picture kept
    /// for the Projects page). The first time, the tips show.
    pub(in crate::launcher_app) fn open_in_editor(&mut self, project: Option<(String, PathBuf)>) {
        self.editor_leave();
        let rec = self.recovery_dir();
        let r = self.editor.open_with(project.as_ref().map(|(n, d)| (n.as_str(), d.as_path())), project.as_ref().map(|_| rec.as_path()));
        self.go(Section::Create);
        self.haptic(0);
        if let Err(e) = r {
            self.editor.message = format!("Could not open it: {}", e.message);
            return;
        }
        let seen = self.launcher.setting(TIPS_SEEN_KEY);
        self.editor.tips.on_open(seen.as_deref());
        if let Ok(steps) = std::env::var("OKAY_APP_EDITOR") {
            self.editor.try_steps(&steps);
            if steps.split(';').any(|s| s.trim() == "thumb") {
                self.editor_save_thumbnail();
            }
            if self.editor.choice.is_some() {
                self.open_sheet(Sheet::EditorChoice);
            }
        }
    }

    /// Close the open project: a small picture of its scene is kept for the Projects page first.
    pub(super) fn editor_leave(&mut self) {
        if self.editor.is_open() {
            self.editor_save_thumbnail();
            self.editor.projects_version = self.editor.projects_version.wrapping_add(1);
            // the Projects page reads again
        }
        self.editor.close();
    }

    /// The tips were seen (or skipped): remembered in launcher.cfg.
    fn tips_done(&mut self) {
        let _ = self.launcher.set_setting(TIPS_SEEN_KEY, "1");
    }

    /// The touch editor over the page at (x, y), `w` x `h`; `top` is how far the notch reaches in.
    pub(in crate::launcher_app) fn editor_screen(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, top: f32) {
        let t0 = std::time::Instant::now();
        self.editor.perf().raster_ms = 0.0;
        let dt = (self.now - self.editor_last_now()).clamp(0.0, 0.1) as f32;
        self.editor.last_now = self.now;
        self.editor.tick(dt);
        self.editor_2d_tick(f); // the photo picker's answer, the animation preview (twod_screen.rs)
        let playing = self.editor.play.is_some();
        if self.editor.logic.is_some() && !playing {
            return self.logic_screen(f, x, y, w, h, top); // the selected object's logic (logic.rs)
        }
        let panel = if playing { Panel::None } else { self.editor.panel };
        let mut lay = layout::layout(x, y, w, h, top, panel);
        if playing {
            // the game gets everything under the bar
            lay.view = R::new(x, lay.view.y, w, y + h - lay.view.y);
            lay.objects = None;
            lay.settings = None;
        }
        // the tips lie over everything: what is under them takes no taps
        let tips = self.editor.tips.showing().is_some() && !playing;
        let panel2d = self.editor.twod.panel.is_some() && !playing; // a 2D panel lies over everything too
        let was_blocked = self.k.blocked;
        if tips || panel2d {
            self.k.blocked = true;
        }
        let l = self.k.l;
        f.fill_rect(x, y, w, h, l.page, 0.0);
        self.editor_view(f, lay.view, dt, lay.split);
        if let Some(r) = lay.objects {
            self.editor_objects(f, r, lay.split);
        }
        if let Some(r) = lay.settings {
            self.editor_settings(f, r, lay.split);
        }
        if !f.pointer().2 {
            self.editor.scrub = None; // a number's drag ended (handled above while Object Settings shows)
        }
        if !playing {
            self.editor_toolbar(f, lay.toolbar, lay.split);
        }
        self.editor_bar(f, lay.bar);
        if !playing {
            let above = lay.view.y + lay.view.h;
            self.editor_snack(f, lay.view.x, above, lay.view.w);
        }
        self.k.blocked = was_blocked;
        if tips {
            self.editor_tips(f, x, y, w, h);
        } else if panel2d {
            self.editor_2d_panel(f, x, y, w, h);
        }
        self.editor_said();
        if self.editor.perf.on() {
            let screen = if playing {
                "play"
            } else {
                match panel {
                    Panel::Objects if !lay.split => "objects",
                    Panel::Settings if !lay.split => "settings",
                    _ if lay.split => "tablet",
                    _ => "scene",
                }
            };
            let raster = self.editor.perf.raster_ms;
            let ms = t0.elapsed().as_secs_f64() * 1000.0 - raster;
            self.editor.perf.add(screen, ms);
            if raster > 0.0 {
                self.editor.perf.add("3d-picture", raster); // the software picture, on its own (not the editor's work)
            }
        }
    }

    /// Time a sheet's or a page's drawing (OKAY_PERF_DUMP).
    pub(super) fn timed<T>(&mut self, screen: &str, body: impl FnOnce(&mut App) -> T) -> T {
        if !self.editor.perf().on() {
            return body(self);
        }
        let t0 = std::time::Instant::now();
        let r = body(self);
        let ms = t0.elapsed().as_secs_f64() * 1000.0;
        self.editor.perf.add(screen, ms);
        r
    }

    fn editor_last_now(&self) -> f64 {
        if self.editor.last_now > 0.0 {
            self.editor.last_now
        } else {
            self.now
        }
    }

    // ---- the top bar -------------------------------------------------------------------------------------------------------

    fn editor_bar(&mut self, f: &mut Frame, r: R) {
        let k = self.k;
        let l = k.l;
        f.fill_rect(r.x, r.y - 200.0, r.w, r.h + 200.0, l.page, 0.0); // also under the notch
        f.fill_rect(r.x, r.y + r.h - 1.0, r.w, 1.0, l.line, 0.0);
        let cy = r.y + r.h * 0.5;
        let playing = self.editor.play.is_some();
        // Back to the projects (asks first when there is unsaved work)
        if k.icon_button(f, "##edback", r.x + 28.0, cy, 44.0, Icon::ChevronLeft, l.text, None, !playing) {
            if self.editor.unsaved {
                self.editor.confirm_close = true;
            } else {
                self.editor_leave();
                self.go(Section::Create);
            }
            return;
        }
        // Play / Stop at the right edge
        let bx = r.x + r.w - 30.0;
        let mut right = bx - 28.0;
        if playing {
            let hit = k.hit(f, "##edplay", bx - 22.0, cy - 22.0, 44.0, 44.0);
            f.fill_circle(bx, cy, if hit.held { 21.0 } else { 22.0 }, l.danger);
            f.fill_rect(bx - 7.0, cy - 7.0, 14.0, 14.0, l.on_accent, 2.5);
            if hit.pressed {
                self.editor.play_stop();
                self.haptic(0);
            }
        } else if k.icon_button(f, "##edplay", bx, cy, 44.0, Icon::Play, l.on_accent, Some(l.success), true) && self.editor.play_start() {
            self.editor.view_menu = false;
            self.haptic(0);
        }
        // Save, only while there is something to save
        if !playing && self.editor.unsaved && self.editor.project.is_some() {
            let sw = k.width(f, "Save", text::BODY) + 28.0;
            let sx = right - sw;
            if k.button_at(f, "##edsave", sx, cy - 18.0, sw, 36.0, "Save", None, Variant::Tonal, true) {
                self.editor_save();
            }
            right = sx - 8.0;
        }
        // the project's name and whether it is saved
        let tx = r.x + 54.0;
        let tw = (right - tx).max(40.0);
        let name = self.editor.project.as_ref().map(|(n, _)| n.clone()).unwrap_or_else(|| "Empty scene".into());
        let title = style::fit(&name, tw, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, tx, cy - 17.0, &title, l.text, text::HEADLINE);
        let (state, sc) = if playing {
            ("Playing", l.success)
        } else if self.editor.project.is_none() {
            ("Not in a project", l.dim)
        } else if self.editor.unsaved {
            ("Not saved yet", l.warning)
        } else {
            ("Saved", l.dim)
        };
        f.fill_circle(tx + 4.0, cy + 12.0, 3.5, sc);
        f.draw_text(tx + 12.0, cy + 4.0, state, l.dim, text::CAPTION);
    }

    /// Save (the Projects page's picture is kept when the project is left, not on every save: no extra drawing on the frame).
    pub(super) fn editor_save(&mut self) {
        self.editor.save();
    }

    // ---- the Scene view ----------------------------------------------------------------------------------------------------

    fn editor_view(&mut self, f: &mut Frame, v: R, dt: f32, split: bool) {
        let k = self.k;
        let playing = self.editor.play.is_some();
        // the controls drawn on the view (their presses are not taps on the scene): last frame's places of the floating ones
        let view_btn = R::new(v.x + v.w - 56.0, v.y + 10.0, 46.0, 46.0);
        let pad = R::new(v.x + 12.0, v.y + v.h - 162.0, 150.0, 150.0);
        let jump = R::new(v.x + v.w - 100.0, v.y + v.h - 100.0, 88.0, 88.0);
        let stop = R::new(v.x + (v.w - 104.0) * 0.5, v.y + v.h - 64.0, 104.0, 48.0);
        let mut controls: Vec<R> = if playing { vec![pad, jump, stop] } else { vec![view_btn] };
        if !playing && self.editor.snap {
            controls.push(R::new(v.x, v.y, 150.0, 56.0)); // the Snap on chip
        }
        if !playing {
            controls.extend(self.editor.ctx_rect);
            controls.extend(self.editor.menu_rect);
            controls.extend(self.editor.snack_rect);
        }
        let banner_h = if self.editor.confirm_close || self.editor.recovered > 0 { 132.0 } else { 0.0 };
        if banner_h > 0.0 {
            controls.push(R::new(v.x, v.y, v.w, banner_h + 16.0));
        }
        let (px, py, down) = f.pointer();
        let on_control = controls.iter().any(|c| c.contains(px, py));
        let blocked = k.blocked;
        let (pw, ph) = layout::picture_size(v.w, v.h, 1024);
        let sx = pw as f32 / v.w.max(1.0);
        let sy = ph as f32 / v.h.max(1.0);
        // Play: one frame of the game first, with the controls held and the finger as the mouse
        if playing {
            self.editor.held_keys.clear();
            for (i, (_, keys)) in CONTROLS.iter().enumerate() {
                let r = control_rect(pad, jump, i);
                if !blocked && down && r.contains(px, py) {
                    for key in keys {
                        if !self.editor.held_keys.contains(key) {
                            self.editor.held_keys.push(key);
                        }
                    }
                }
            }
            let finger = (v.contains(px, py) && !on_control).then_some(((px - v.x) * sx, (py - v.y) * sy, down));
            self.editor.play_frame(dt.max(1.0 / 120.0), finger);
        } else if !blocked && self.editor_paint_takes(f, v, sx, sy, on_control) {
            // one finger paints the tile map (twod_screen.rs)
        } else if !blocked {
            // the fingers: orbit, slide, pinch, tap, double tap, long press, a handle's drag
            let g = f.gesture();
            let input = super::touch::TouchInput {
                x: (px - v.x) * sx,
                y: (py - v.y) * sy,
                down,
                inside: v.contains(px, py) && !on_control,
                now: self.now,
                pinch: g.pinch,
                pinch_delta: g.pinch_delta,
                center: ((g.center.0 - v.x) * sx, (g.center.1 - v.y) * sy),
                wheel: if v.contains(px, py) { g.wheel } else { 0.0 },
                alt_held: g.alt_held,
            };
            let mut touch = std::mem::take(&mut self.editor.touch);
            let ed = &mut self.editor;
            let actions = touch.step(&input, |x, y| ed.handle_at(x, y));
            self.editor.touch = touch;
            for a in actions {
                use super::touch::Action;
                if !matches!(a, Action::Zoom(_) | Action::Pan(..)) {
                    self.editor.view_menu = false;
                }
                match a {
                    Action::Orbit(yaw, pitch) if self.editor.is_2d => {
                        // a 2D scene is not turned: one finger slides it
                        let k = super::touch::ORBIT_DEGREES_PER_POINT;
                        self.editor.pan(-yaw / k, pitch / k);
                    }
                    Action::Orbit(yaw, pitch) => self.editor.orbit(yaw, pitch),
                    Action::Pan(dx, dy) => self.editor.pan(dx, dy),
                    Action::Zoom(z) => self.editor.zoom(z),
                    Action::Tap(x, y) => self.editor.pick(x, y),
                    Action::DoubleTap(x, y) => {
                        self.editor.pick(x, y);
                        self.editor.frame_selected();
                    }
                    Action::LongPress(x, y) => {
                        // pick it and open what can be done with it
                        self.editor.pick(x, y);
                        if self.editor.selected.is_some() {
                            self.haptic(1);
                            self.open_sheet(Sheet::EditorMore);
                        }
                    }
                    Action::DragBegin(x, y) => {
                        if self.editor.drag_begin(x, y) {
                            self.haptic(0);
                        }
                    }
                    Action::DragMove(x, y) => self.editor.drag_move(x, y),
                    Action::DragEnd(keep) => self.editor.drag_end(keep),
                }
            }
        }
        // the picture and what goes over it
        let _ = k.hit(f, "##sceneview", v.x, v.y, v.w, v.h);
        {
            // drawn at the screen's own pixels (sharp), with fewer while a finger moves the camera
            let (pixels, iw, ih, version) = self.editor.picture(pw, ph, f.pixel_scale());
            let pic = crate::Picture::Pixels { key: "##sceneview", rgba: pixels, width: iw, height: ih, version };
            f.image(pic, v.x, v.y, v.w, v.h, 0.0);
        }
        let overlay = std::mem::take(&mut self.editor.overlay);
        let handles: &[f32] = if self.editor.twod.paint.is_some() { &[] } else { &overlay }; // no handles while painting
        f.clipped(v.x, v.y, v.w, v.h, |f| draw_overlay(f, handles, v, sx, sy, self.editor.tool));
        let sel = if self.editor.selected.is_some() && !playing {
            layout::overlay_bounds(&overlay, ffi::OKAY_VIEW_RECORD, ffi::OKAY_VIEW_OUTLINE..=ffi::OKAY_VIEW_CENTRE, (v.x, v.y), sx, sy)
        } else {
            None
        };
        self.editor.overlay = overlay;
        if !playing {
            self.editor_2d_over_view(f, v, sx, sy); // the brush under the finger and the paint strip
        }
        if playing {
            self.editor.ctx_rect = None;
            self.editor.menu_rect = None;
            self.editor_play_controls(f, v, pad, jump, stop);
        } else {
            self.editor_view_controls(f, v, view_btn, sel, split);
        }
        if self.editor.confirm_close {
            self.editor_close_question(f, v);
        } else if self.editor.recovered > 0 && !playing {
            self.editor_recovered_question(f, v);
        }
    }

    fn editor_view_controls(&mut self, f: &mut Frame, v: R, view_btn: R, sel: Option<(f32, f32, f32, f32)>, split: bool) {
        let k = self.k;
        let l = k.l;
        // Snap to grid, shown while it is on (a tap turns it off)
        if self.editor.snap {
            let label = "Snap on";
            let cw = k.width(f, label, text::BODY - 1.0) + 50.0;
            let hit = k.hit(f, "##snapchip", v.x + 10.0, v.y + 12.0, cw, 40.0);
            f.fill_rect(v.x + 10.0, v.y + 12.0, cw, 40.0, if hit.held { l.accent_pressed } else { l.accent }, radius::PILL);
            glyph::glyph(f, Glyph::Grid, v.x + 30.0, v.y + 32.0, 16.0, l.on_accent);
            k.strong(f, v.x + 44.0, v.y + 22.0, label, l.on_accent, text::BODY - 1.0);
            if hit.pressed {
                self.editor.set_snap(false);
            }
        }
        // the view menu's button (top right)
        let hit = k.hit(f, "##viewbtn", view_btn.x, view_btn.y, view_btn.w, view_btn.h);
        let open = self.editor.view_menu;
        let (cx, cy) = (view_btn.x + view_btn.w * 0.5, view_btn.y + view_btn.h * 0.5);
        f.fill_circle(cx, cy, 22.0, if open || hit.held { l.accent } else { ON_VIEW });
        glyph::glyph(f, Glyph::View, cx, cy, 20.0, ON_VIEW_INK);
        if hit.pressed {
            self.editor.view_menu = !open;
            self.haptic(0);
        }
        // nothing in the scene: say where to start, pointing at Add
        if self.editor.rows.is_empty() {
            let title = "Your scene is empty";
            let msg = "Tap Add at the bottom left to put something in it.";
            let pw = (v.w - 48.0).min(300.0);
            let ph = k.para_height(f, msg, text::BODY, pw);
            let (bx, by) = (v.x + (v.w - pw) * 0.5, v.y + v.h * 0.4);
            f.fill_rect(bx - 16.0, by - 14.0, pw + 32.0, ph + 54.0, ON_VIEW, radius::LARGE);
            let tw = k.width(f, title, text::HEADLINE);
            k.strong(f, bx + (pw - tw) * 0.5, by, title, ON_VIEW_INK, text::HEADLINE);
            k.para_at(f, bx, by + 28.0, msg, text::BODY, ON_VIEW_INK, pw, true);
        } else if self.editor.selected.is_none() && self.editor.snack.as_ref().is_none_or(|s| !s.live(self.now)) {
            let msg = "Tap an object to pick it";
            let mw = k.width(f, msg, text::BODY - 1.0) + 32.0;
            f.fill_rect(v.x + (v.w - mw) * 0.5, v.y + v.h - 50.0, mw, 36.0, ON_VIEW, radius::PILL);
            f.draw_text(v.x + (v.w - mw) * 0.5 + 16.0, v.y + v.h - 41.0, msg, ON_VIEW_INK, text::BODY - 1.0);
        }
        self.editor_context_bar(f, v, sel, split);
        self.editor_view_menu(f, v, view_btn);
    }

    /// The selected object's buttons, floating above it (under it when there is no room).
    fn editor_context_bar(&mut self, f: &mut Frame, v: R, sel: Option<(f32, f32, f32, f32)>, split: bool) {
        let k = self.k;
        let mut items = ctx_items(split, self.editor.is_2d);
        let extra = self.editor_2d_ctx();
        if extra.is_some() {
            items.push(Ctx::TwoD);
        }
        // six buttons (Logic and a 2D one) are narrowed to fit a phone's width, not cut off at its edge
        let cw = CTX_W.min(((v.w - 24.0) / items.len() as f32).max(44.0));
        let w = cw * items.len() as f32 + 8.0;
        let busy = self.editor.touch.dragging() || self.editor.view_menu || self.editor.twod.paint.is_some(); // not under the view menu or while painting
        let Some(r) = layout::context_bar(sel, v, w, CTX_H + 8.0, 14.0).filter(|_| !busy) else {
            self.editor.ctx_rect = None;
            return;
        };
        self.editor.ctx_rect = Some(r);
        f.fill_rect(r.x, r.y, r.w, r.h, ON_VIEW, radius::LARGE);
        let mut chosen = None;
        for (i, c) in items.iter().enumerate() {
            let bx = r.x + 4.0 + cw * i as f32;
            let hit = k.hit(f, &format!("##ctx{}", i), bx, r.y + 4.0, cw, CTX_H);
            if hit.held {
                f.fill_rect(bx + 2.0, r.y + 4.0, cw - 4.0, CTX_H, Rgba::rgba(255, 255, 255, 40), radius::MEDIUM);
            }
            let (sym, word) = match (c, extra) {
                (Ctx::TwoD, Some((i, w))) => (Sym::I(i), w),
                _ => ctx_face(*c),
            };
            let ink = if *c == Ctx::Delete { Rgba::rgb(255, 130, 130) } else { ON_VIEW_INK };
            draw_sym(f, sym, bx + cw * 0.5, r.y + 23.0, 22.0, ink);
            let ww = k.width(f, word, text::CAPTION);
            f.draw_text(bx + (cw - ww) * 0.5, r.y + 39.0, word, ink, text::CAPTION);
            if hit.pressed {
                chosen = Some(*c);
            }
        }
        if let Some(c) = chosen {
            self.haptic(0);
            self.editor_object_action(c);
        }
    }

    fn editor_object_action(&mut self, c: Ctx) {
        match c {
            Ctx::Logic => {
                self.editor.logic_open();
            }
            Ctx::Duplicate => {
                self.editor.duplicate_selected();
            }
            Ctx::Delete => {
                self.editor.delete_selected();
            }
            Ctx::Settings => {
                self.editor.panel = Panel::Settings;
                self.editor.more_settings = false;
            }
            Ctx::Focus => self.editor.frame_selected(),
            Ctx::Drop => {
                self.editor.drop_selected();
            }
            Ctx::TwoD => self.editor_2d_ctx_action(),
        }
    }

    /// The view menu under its button: look from a side, or at everything.
    fn editor_view_menu(&mut self, f: &mut Frame, v: R, btn: R) {
        if !self.editor.view_menu {
            self.editor.menu_rect = None;
            return;
        }
        let k = self.k;
        let l = k.l;
        let mut rows: Vec<(&str, Option<Side>)> = Vec::new();
        if !self.editor.is_2d {
            rows.push(("Look from the front", Some(Side::Front)));
            rows.push(("Look from the side", Some(Side::Side)));
            rows.push(("Look from the top", Some(Side::Top)));
        }
        rows.push(("Show everything", None));
        let mw = 220.0f32.min(v.w - 20.0);
        let r = R::new(btn.x + btn.w - mw, btn.y + btn.h + 8.0, mw, 48.0 * rows.len() as f32 + 8.0);
        self.editor.menu_rect = Some(r);
        f.fill_rect(r.x, r.y, r.w, r.h, l.elevated, radius::LARGE);
        f.stroke_rect(r.x, r.y, r.w, r.h, l.line, radius::LARGE, 1.0);
        let mut chosen = None;
        for (i, (label, side)) in rows.iter().enumerate() {
            let ry = r.y + 4.0 + 48.0 * i as f32;
            let hit = k.hit(f, &format!("##vm{}", i), r.x + 4.0, ry, r.w - 8.0, 48.0);
            if hit.held {
                f.fill_rect(r.x + 4.0, ry, r.w - 8.0, 48.0, l.fill_pressed, radius::MEDIUM);
            }
            k.strong(f, r.x + 18.0, ry + 15.0, label, l.text, text::BODY);
            if hit.pressed {
                chosen = Some(*side);
            }
        }
        if let Some(side) = chosen {
            match side {
                Some(s) => self.editor.look_from(s),
                None => self.editor.show_everything(),
            }
            self.editor.view_menu = false;
            self.haptic(0);
        }
    }

    fn editor_play_controls(&mut self, f: &mut Frame, v: R, pad: R, jump: R, stop: R) {
        let k = self.k;
        let (px, py, down) = f.pointer();
        for (i, (label, _)) in CONTROLS.iter().enumerate() {
            let r = control_rect(pad, jump, i);
            let held = down && r.contains(px, py);
            let _ = k.hit(f, &format!("##pc{}", i), r.x, r.y, r.w, r.h);
            f.fill_circle(r.x + r.w * 0.5, r.y + r.h * 0.5, r.w * 0.5, Rgba::rgba(20, 22, 28, if held { 220 } else { 140 }));
            if i == 4 {
                let lw = k.width(f, label, text::BODY);
                k.strong(f, r.x + (r.w - lw) * 0.5, r.y + r.h * 0.5 - 9.0, label, ON_VIEW_INK, text::BODY);
            } else {
                let icon = [Icon::ArrowUp, Icon::ChevronLeft, Icon::ArrowUp, Icon::ChevronRight][i];
                let (cx, cy) = (r.x + r.w * 0.5, r.y + r.h * 0.5);
                if i == 2 {
                    // down: the up arrow, turned by drawing a V
                    f.line(cx - 8.0, cy - 4.0, cx, cy + 5.0, ON_VIEW_INK, 2.5);
                    f.line(cx, cy + 5.0, cx + 8.0, cy - 4.0, ON_VIEW_INK, 2.5);
                } else {
                    f.icon(icon, cx, cy, 22.0, ON_VIEW_INK);
                }
            }
        }
        // Stop, in a thumb's reach between the controls
        let hit = k.hit(f, "##floatstop", stop.x, stop.y, stop.w, stop.h);
        f.fill_rect(
            stop.x,
            stop.y,
            stop.w,
            stop.h,
            if hit.held { k.l.danger.mix(Rgba::rgb(0, 0, 0), 0.2) } else { k.l.danger },
            radius::PILL,
        );
        f.fill_rect(stop.x + 22.0, stop.y + stop.h * 0.5 - 7.0, 14.0, 14.0, ON_VIEW_INK, 2.5);
        k.strong(f, stop.x + 46.0, stop.y + stop.h * 0.5 - 10.0, "Stop", ON_VIEW_INK, text::HEADLINE - 1.0);
        if hit.pressed {
            self.editor.play_stop();
            self.haptic(0);
            return;
        }
        // the game's errors (scripts, missing files), newest last
        let Some(p) = self.editor.play.as_ref() else { return };
        if p.errors.len() > p.errors_hidden {
            let shown: Vec<String> = p.errors[p.errors_hidden..].iter().rev().take(3).cloned().collect();
            let bw = (v.w - 24.0).min(520.0);
            let text_w = bw - 64.0;
            let mut bh = 40.0;
            for e in &shown {
                bh += k.para_height(f, e, text::CAPTION + 0.5, text_w) + 6.0;
            }
            let (bx, by) = (v.x + 12.0, v.y + 12.0);
            f.fill_rect(bx, by, bw, bh, Rgba::rgba(60, 14, 18, 225), radius::MEDIUM);
            let n = p.errors.len() - p.errors_hidden;
            k.strong(
                f,
                bx + 14.0,
                by + 10.0,
                &format!("{} error{} in the game", n, if n == 1 { "" } else { "s" }),
                Rgba::rgb(255, 200, 200),
                text::BODY,
            );
            let mut ty = by + 36.0;
            for e in &shown {
                ty += k.para_at(f, bx + 14.0, ty, e, text::CAPTION + 0.5, Rgba::rgb(250, 230, 230), text_w, false) + 6.0;
            }
            let total = p.errors.len();
            if k.icon_button(f, "##hideerr", bx + bw - 24.0, by + 22.0, 36.0, Icon::Close, Rgba::rgb(255, 220, 220), None, true) {
                if let Some(p) = self.editor.play.as_mut() {
                    p.errors_hidden = total;
                }
            }
        }
    }

    fn editor_close_question(&mut self, f: &mut Frame, v: R) {
        let k = self.k.with_col((v.w - 48.0).min(420.0));
        let l = k.l;
        let (bx, by) = (v.x + (v.w - k.col) * 0.5 - 12.0, v.y + 12.0);
        f.fill_rect(bx, by, k.col + 24.0, 132.0, l.elevated, radius::LARGE);
        f.stroke_rect(bx, by, k.col + 24.0, 132.0, l.line, radius::LARGE, 1.0);
        k.strong(f, bx + 14.0, by + 14.0, "Save your changes before closing?", l.text, text::HEADLINE);
        let bw = split(k.col, 3);
        let y = by + 66.0;
        let x0 = bx + 12.0;
        if k.button_at(f, "##cq0", x0, y, bw, BUTTON_H, "Save", None, Variant::Primary, true) {
            self.editor.confirm_close = false;
            if self.editor.save() {
                self.editor_leave();
                self.go(Section::Create);
            }
        } else if k.button_at(f, "##cq1", x0 + bw + space::S, y, bw, BUTTON_H, "Don't save", None, Variant::Destructive, true) {
            self.editor_leave();
            self.go(Section::Create);
            self.status = "Closed. A recovery copy of the unsaved work was kept.".into();
        } else if k.button_at(f, "##cq2", x0 + 2.0 * (bw + space::S), y, bw, BUTTON_H, "Cancel", None, Variant::Secondary, true) {
            self.editor.confirm_close = false;
        }
    }

    fn editor_recovered_question(&mut self, f: &mut Frame, v: R) {
        let k = self.k.with_col((v.w - 48.0).min(420.0));
        let l = k.l;
        let (bx, by) = (v.x + (v.w - k.col) * 0.5 - 12.0, v.y + 12.0);
        f.fill_rect(bx, by, k.col + 24.0, 132.0, l.elevated, radius::LARGE);
        f.stroke_rect(bx, by, k.col + 24.0, 132.0, l.line, radius::LARGE, 1.0);
        k.strong(f, bx + 14.0, by + 14.0, "Unsaved work from last time was found", l.text, text::HEADLINE);
        f.draw_text(bx + 14.0, by + 38.0, "Bring it back into this scene, or delete it.", l.dim, text::CAPTION + 0.5);
        let bw = split(k.col, 2);
        let y = by + 66.0;
        if k.button_at(f, "##rq0", bx + 12.0, y, bw, BUTTON_H, "Bring it back", None, Variant::Primary, true) {
            self.editor.answer_recovered(true);
        } else if k.button_at(f, "##rq1", bx + 12.0 + bw + space::S, y, bw, BUTTON_H, "Delete it", None, Variant::Secondary, true) {
            self.editor.answer_recovered(false);
        }
    }

    // ---- the toolbar -------------------------------------------------------------------------------------------------------

    fn editor_toolbar(&mut self, f: &mut Frame, r: R, split: bool) {
        let k = self.k;
        let l = k.l;
        f.fill_rect(r.x, r.y, r.w, r.h, l.elevated, 0.0);
        f.fill_rect(r.x, r.y, r.w, 1.0, l.line, 0.0);
        let items = toolbar_items(split);
        let slots = layout::slots(R::new(r.x + 4.0, r.y, r.w - 8.0, r.h), items.len());
        let mut pressed = None;
        for (i, (item, s)) in items.iter().zip(slots).enumerate() {
            let (sym, word, on, enabled) = match item {
                Bar::Add => (Sym::I(Icon::Plus), "Add", false, true),
                Bar::Objects => (Sym::G(Glyph::List), "Objects", self.editor.panel == Panel::Objects, true),
                Bar::Tool(t) => {
                    let g = match t {
                        Tool::Move => Glyph::Move,
                        Tool::Rotate => Glyph::Rotate,
                        Tool::Size => Glyph::Size,
                    };
                    (Sym::G(g), t.label(), self.editor.tool == *t, true)
                }
                Bar::Undo => (Sym::I(Icon::Undo), "Undo", false, self.editor.can_undo),
                Bar::Redo => (Sym::I(Icon::Redo), "Redo", false, self.editor.can_redo),
                Bar::More => (Sym::I(Icon::More), "More", false, true),
            };
            let hit = if enabled { k.hit(f, &format!("##tb{}", i), s.x, s.y + 2.0, s.w, s.h - 4.0) } else { Default::default() };
            let (bx, bw) = (s.x + 3.0, s.w - 6.0);
            if *item == Bar::Add {
                f.fill_rect(bx, s.y + 6.0, bw, s.h - 12.0, if hit.held { l.accent_pressed } else { l.accent }, radius::MEDIUM);
            } else if on {
                f.fill_rect(bx, s.y + 6.0, bw, s.h - 12.0, l.tonal, radius::MEDIUM);
            } else if hit.held {
                f.fill_rect(bx, s.y + 6.0, bw, s.h - 12.0, l.fill_pressed, radius::MEDIUM);
            }
            let ink = if *item == Bar::Add {
                l.on_accent
            } else if !enabled {
                l.faint
            } else if on {
                l.accent.mix(l.text, 0.2)
            } else {
                l.text
            };
            draw_sym(f, sym, s.x + s.w * 0.5, s.y + 24.0, 22.0, ink);
            let size = if s.w < 58.0 { text::CAPTION - 0.5 } else { text::CAPTION };
            let ww = k.width(f, word, size);
            f.draw_text(s.x + (s.w - ww) * 0.5, s.y + 39.0, word, ink, size);
            if hit.pressed {
                pressed = Some(*item);
            }
        }
        let Some(item) = pressed else { return };
        self.haptic(0);
        self.editor.view_menu = false;
        match item {
            Bar::Add => self.open_add_sheet(),
            Bar::Objects => {
                self.editor.panel = if self.editor.panel == Panel::Objects { Panel::None } else { Panel::Objects };
            }
            Bar::Tool(t) => {
                self.editor.tool = t;
                self.editor.stale();
            }
            Bar::Undo => {
                self.editor.snack = None;
                self.editor.undo();
            }
            Bar::Redo => {
                self.editor.redo();
            }
            Bar::More => self.open_sheet(Sheet::EditorMore),
        }
    }

    fn open_add_sheet(&mut self) {
        self.editor.read_add_items();
        self.open_sheet(Sheet::AddObject);
    }

    // ---- the note with Undo -----------------------------------------------------------------------------------------------

    /// The note after an add, a copy or a delete, just over the bottom of the view, with Undo.
    fn editor_snack(&mut self, f: &mut Frame, x: f32, bottom: f32, w: f32) {
        let now = self.now;
        let Some(s) = self.editor.snack.clone().filter(|s| s.live(now)) else {
            self.editor.snack = None;
            self.editor.snack_rect = None;
            return;
        };
        let k = self.k;
        let l = k.l;
        let a = s.alpha(now);
        let sw = (w - 24.0).min(440.0);
        let undo_w = if s.undo { 76.0 } else { 0.0 };
        let tw = sw - 32.0 - undo_w;
        let th = k.para_height(f, &s.text, text::BODY - 0.5, tw);
        let sh = (th + 24.0).max(52.0);
        let r = R::new(x + (w - sw) * 0.5, bottom - sh - 12.0, sw, sh);
        self.editor.snack_rect = Some(r);
        f.fill_rect(r.x, r.y, r.w, r.h, Rgba::rgb(40, 42, 50).alpha(0.96 * a), radius::MEDIUM);
        k.para_at(f, r.x + 16.0, r.y + (sh - th) * 0.5, &s.text, text::BODY - 0.5, ON_VIEW_INK.alpha(a), tw, false);
        if s.undo {
            let hit = k.hit(f, "##snackundo", r.x + r.w - undo_w - 6.0, r.y + 4.0, undo_w, sh - 8.0);
            if hit.held {
                f.fill_rect(r.x + r.w - undo_w - 6.0, r.y + 4.0, undo_w, sh - 8.0, Rgba::rgba(255, 255, 255, 30), radius::SMALL);
            }
            let uw = k.width(f, "Undo", text::BODY);
            k.strong(
                f,
                r.x + r.w - undo_w - 6.0 + (undo_w - uw) * 0.5,
                r.y + sh * 0.5 - 10.0,
                "Undo",
                l.accent.mix(ON_VIEW_INK, 0.35).alpha(a),
                text::BODY,
            );
            if hit.pressed {
                self.editor.undo_from_note();
                self.editor.snack_rect = None;
                self.haptic(0);
            }
        }
    }

    // ---- the first-time tips -----------------------------------------------------------------------------------------------

    fn editor_tips(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32) {
        let Some(tip) = self.editor.tips.showing() else { return };
        let i = self.editor.tips.card.unwrap_or(0);
        let k = self.k;
        let l = k.l;
        let mut done = None;
        f.layer("##tipsdim", x, y, w, h, l.scrim, |f| {
            let cw = (w - 32.0).min(400.0);
            let pad = 22.0;
            let art_h = 150.0;
            let tw = cw - 2.0 * pad;
            let lh = k.para_height(f, tip.line, text::BODY, tw);
            let ch = art_h + 26.0 + 30.0 + lh + 26.0 + 18.0 + BUTTON_H + pad;
            let (cx, cy) = (x + (w - cw) * 0.5, y + h - ch - 40.0f32.max(h * 0.08));
            f.fill_rect(cx, cy, cw, ch, l.elevated, 22.0);
            f.clipped(cx, cy, cw, art_h, |f| {
                f.fill_rect(cx, cy, cw, art_h + 22.0, l.accent.mix(l.page, 0.55), 22.0);
                tip_art(f, tip.art, cx + cw * 0.5, cy + art_h * 0.5, l.accent);
            });
            let mut ty = cy + art_h + 22.0;
            k.strong(f, cx + pad, ty, tip.title, l.text, text::TITLE);
            ty += 34.0;
            k.para_at(f, cx + pad, ty, tip.line, text::BODY, l.dim, tw, false);
            ty += lh + 20.0;
            // the dots: which card of how many
            let mut dx = cx + pad;
            for d in 0..TIPS.len() {
                let dw = if d == i { 20.0 } else { 8.0 };
                f.fill_rect(dx, ty, dw, 8.0, if d == i { l.accent } else { l.faint }, radius::PILL);
                dx += dw + 6.0;
            }
            ty += 22.0;
            let bw = split(tw, 2);
            if k.button_at(f, "##tipskip", cx + pad, ty, bw, BUTTON_H, "Skip", None, Variant::Secondary, true) {
                done = Some(false);
            } else if k.button_at(
                f,
                "##tipnext",
                cx + pad + bw + space::S,
                ty,
                bw,
                BUTTON_H,
                self.editor.tips.next_label(),
                None,
                Variant::Primary,
                true,
            ) {
                done = Some(true);
            }
        });
        match done {
            Some(true) => {
                if self.editor.tips.advance() {
                    self.tips_done();
                }
                self.haptic(0);
            }
            Some(false) if self.editor.tips.skip() => self.tips_done(),
            _ => {}
        }
    }

    // ---- the Add sheet -----------------------------------------------------------------------------------------------------

    /// Sheet::AddObject's body: the shapes, characters and players, lights, the camera, sprites and the rest, as big tiles
    /// with a picture of each, by group.
    pub(in crate::launcher_app) fn editor_add_sheet(&mut self, f: &mut Frame) -> bool {
        self.timed("add", |a| a.editor_add_sheet_body(f))
    }

    fn editor_add_sheet_body(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if !self.editor.is_open() {
            k.note(f, Icon::Info, k.l.info, "Open a project first.");
            return false;
        }
        if self.editor.add_items.is_empty() {
            self.editor.read_add_items();
        }
        let cols = if k.col >= 520.0 {
            5
        } else if k.col >= 420.0 {
            4
        } else {
            3
        };
        let first_shapes = cols * FIRST_SHAPE_ROWS;
        let ed = &mut self.editor;
        let src = &ed.add_items;
        // the groups, worked out once per menu and column count (not every frame)
        let grouped = ed.add_memo.get((ed.add_version, cols), || {
            let mut shapes = 0;
            let all: Vec<(String, AddItem)> = src
                .iter()
                .map(|i| {
                    let mut g = add_group(i).to_string();
                    if g == "Shapes" {
                        shapes += 1;
                        if shapes > first_shapes {
                            g = "More shapes".into();
                        }
                    }
                    (g, i.clone())
                })
                .collect();
            let mut groups: Vec<String> =
                GROUP_ORDER.iter().filter(|g| all.iter().any(|(ig, _)| ig == *g)).map(|g| g.to_string()).collect();
            for (g, _) in &all {
                if !groups.contains(g) {
                    groups.push(g.clone());
                }
            }
            groups
                .into_iter()
                .map(|g| {
                    let items = all.iter().filter(|(ig, _)| *ig == g).map(|(_, i)| i.clone()).collect();
                    (g, items)
                })
                .collect()
        });
        f.draw_text(f.cursor().0 + 4.0, f.cursor().1, "It goes where you are looking, on the ground.", k.l.dim, text::BODY - 1.0);
        f.reserve(k.col, text::BODY * 1.4);
        let tw = split(k.col, cols);
        let th = 104.0;
        let mut chosen: Option<AddItem> = None;
        for (g, items) in grouped {
            k.section(f, g, None);
            let (x, y) = f.cursor();
            for (i, item) in items.iter().enumerate() {
                let (cx, cy) = (x + (i % cols) as f32 * (tw + space::S), y + (i / cols) as f32 * (th + space::S));
                let hit = k.hit(f, &format!("##add{}{}", g, i), cx, cy, tw, th);
                k.card(f, cx, cy, tw, th, hit.held);
                let pic = glyph::pic_of(&item.id, &item.label, item.template);
                let c = match pic {
                    glyph::Pic::Sun | glyph::Pic::Bulb | glyph::Pic::Spot => Rgba::rgb(250, 200, 70),
                    glyph::Pic::Camera => Rgba::rgb(90, 150, 235),
                    glyph::Pic::Person => Rgba::rgb(70, 120, 225),
                    glyph::Pic::Sprite => k.l.success,
                    _ => Rgba::rgb(140, 120, 240),
                };
                glyph::pic(f, pic, cx + tw * 0.5, cy + 38.0, 50.0, c);
                let label = style::fit(&item.label, tw - 10.0, |s| f.measure(s, text::BODY - 1.5).0);
                let lw = k.width(f, &label, text::BODY - 1.5);
                k.strong(f, cx + (tw - lw) * 0.5, cy + 76.0, &label, k.l.text, text::BODY - 1.5);
                if hit.pressed {
                    chosen = Some((*item).clone());
                }
            }
            f.reserve(k.col, items.len().div_ceil(cols) as f32 * (th + space::S));
            if g == "Characters & Players" && !items.iter().any(|i| i.template) {
                k.note(f, Icon::Info, k.l.info, "Object Templates you save in this project (characters, enemies, pickups) show here too.");
            }
        }
        if let Some(item) = chosen {
            if self.editor.add(&item) {
                self.haptic(0);
            }
            self.editor_said();
            return true;
        }
        false
    }

    // ---- the More sheet ----------------------------------------------------------------------------------------------------

    /// Sheet::EditorMore's body: what can be done with the selected object (also what a long press opens), then the scene's
    /// less common jobs (Redo, Save, Snap to grid, the tips again, Close).
    pub(in crate::launcher_app) fn editor_more_sheet(&mut self, f: &mut Frame) -> bool {
        if self.editor.project_menu.is_some() {
            return self.project_menu_sheet(f); // a project's actions on the Create page (start.rs)
        }
        self.timed("more", |a| a.editor_more_sheet_body(f))
    }

    fn editor_more_sheet_body(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if !self.editor.is_open() {
            k.note(f, Icon::Info, k.l.info, "Open a project first.");
            return false;
        }
        let mut close = false;
        if let Some(name) = self.editor.selected_name() {
            k.section(f, &name, None);
            let mut acts: Vec<Ctx> = vec![Ctx::Logic, Ctx::Settings, Ctx::Duplicate, Ctx::Focus];
            if !self.editor.is_2d {
                acts.push(Ctx::Drop);
            }
            acts.push(Ctx::Delete);
            for a in acts {
                let (sym, _) = ctx_face(a);
                let label = match a {
                    Ctx::Logic => "Logic (what it does in the game)",
                    Ctx::Settings => "Object Settings",
                    Ctx::Duplicate => "Duplicate",
                    Ctx::Focus => "Focus on it",
                    Ctx::Drop => "Drop to the ground",
                    Ctx::Delete => "Delete",
                    Ctx::TwoD => "",
                };
                if sheet_row(f, k, &format!("##mo{:?}", a), sym, label, None, a == Ctx::Delete, true) {
                    self.editor_object_action(a);
                    close = true;
                }
            }
        }
        k.section(f, "Scene", None);
        if sheet_row(f, k, "##moredo", Sym::I(Icon::Redo), "Redo", None, false, self.editor.can_redo) {
            self.editor.redo();
            close = true;
        }
        let saved = if self.editor.unsaved { "Not saved yet" } else { "Saved" };
        if sheet_row(f, k, "##mosave", Sym::I(Icon::Save), "Save now", Some(saved), false, self.editor.project.is_some()) {
            self.editor_save();
            close = true;
        }
        if sheet_row(
            f,
            k,
            "##moshare",
            Sym::I(Icon::Friends),
            "Share to test",
            Some("A private code"),
            false,
            self.editor.project.is_some(),
        ) {
            self.share_from_editor(); // the cloud sheet takes this sheet's place (share.rs)
            return false;
        }
        let snap = if self.editor.snap { "On" } else { "Off" };
        if sheet_row(f, k, "##mosnap", Sym::G(Glyph::Grid), "Snap to grid", Some(snap), false, true) {
            let on = !self.editor.snap;
            self.editor.set_snap(on);
            close = true;
        }
        if self.more_sheet_2d(f, k) {
            close = true;
        }
        if sheet_row(f, k, "##motips", Sym::I(Icon::Info), "Show the tips again", None, false, true) {
            self.editor.tips.restart();
            close = true;
        }
        if sheet_row(f, k, "##moclose", Sym::I(Icon::ChevronLeft), "Close the project", None, false, true) {
            if self.editor.unsaved {
                self.editor.confirm_close = true;
            } else {
                self.editor_leave();
                self.go(Section::Create);
            }
            close = true;
        }
        self.editor_said();
        close
    }

    // ---- the picker list ---------------------------------------------------------------------------------------------------

    /// Sheet::EditorChoice's body: every value of the property, the one it has ticked; a tap sets it.
    pub(in crate::launcher_app) fn editor_choice_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        let Some(c) = self.editor.choice.clone() else {
            k.note(f, Icon::Info, k.l.info, "Nothing to choose.");
            return false;
        };
        k.label(f, &c.label);
        let mut close = false;
        for (i, o) in c.options.iter().enumerate() {
            let on = *o == c.now;
            let (x, y) = f.cursor();
            let hit = k.hit(f, &format!("##pick{}", i), x, y, k.col, 52.0);
            if on || hit.held {
                f.fill_rect(x, y, k.col, 52.0, if hit.held { k.l.fill_pressed } else { k.l.tonal }, radius::MEDIUM);
            }
            k.strong(f, x + 16.0, y + 16.0, &super::fields::words(o), k.l.text, text::HEADLINE - 1.0);
            if on {
                f.icon(Icon::Check, x + k.col - 26.0, y + 26.0, 20.0, k.l.accent);
            }
            f.reserve(k.col, 56.0);
            if hit.pressed {
                self.editor.set_property(&c.path, &json_string(o));
                self.editor.choice = None;
                self.haptic(0);
                close = true;
            }
        }
        self.editor_said();
        close
    }

    // ---- Objects -----------------------------------------------------------------------------------------------------------

    fn editor_objects(&mut self, f: &mut Frame, r: R, split: bool) {
        let l = self.k.l;
        f.fill_rect(r.x, r.y, r.w, r.h, if split { l.page.mix(l.card, 0.5) } else { l.elevated }, 0.0);
        f.fill_rect(
            if split { r.x + r.w - 1.0 } else { r.x },
            r.y,
            if split { 1.0 } else { r.w },
            if split { r.h } else { 1.0 },
            l.line,
            0.0,
        );
        let pad = 12.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        let n = self.editor.rows.len();
        k.strong(f, r.x + pad, r.y + 14.0, "Objects", l.text, text::HEADLINE);
        f.draw_text(r.x + pad + k.width(f, "Objects", text::HEADLINE) + 8.0, r.y + 16.0, &format!("{}", n), l.dim, text::BODY - 1.0);
        if !split && k.icon_button(f, "##objclose", r.x + r.w - pad - 18.0, r.y + 24.0, 40.0, Icon::Close, l.dim, Some(l.fill), true) {
            self.editor.panel = Panel::None;
        }
        // the search box (a long scene)
        let search = self.editor.search.get_or_insert_with(|| TextBox::new(64));
        f.set_cursor(r.x + pad, r.y + 46.0);
        f.next_width(r.w - 2.0 * pad);
        f.input("##objsearch", "Search objects", search, false);
        let want = search.text().to_ascii_lowercase();
        let (_, top) = f.cursor();
        let top = top.max(r.y + 92.0);
        let mut tapped = None;
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, top + 4.0);
        f.scroll("##objects_list", k.col + 8.0 + 2.0 * child_pad, r.y + r.h - top - 8.0, |f| {
            if self.editor.is_2d && want.is_empty() {
                self.editor_layers_2d(f, k); // the layers' Show and Lock switches
            }
            if n == 0 {
                k.note(f, Icon::Info, l.info, "No objects yet. Tap Add to put one in.");
                return;
            }
            let key = (self.editor.rows_version, want.clone(), self.editor.selected.clone());
            let ed = &mut self.editor;
            let (rows_src, sel) = (&ed.rows, &ed.selected);
            // built once per list, search and selection (not every frame)
            let (shown, rows) = ed.objects_memo.get(key, || {
                let shown: Vec<usize> =
                    (0..n).filter(|i| want.is_empty() || rows_src[*i].name.to_ascii_lowercase().contains(&want)).collect();
                let rows = shown
                    .iter()
                    .map(|i| {
                        let o = &rows_src[*i];
                        let mut row = crate::launcher_app::kit::Row::new(o.name.clone()).icon(o.icon, kind_color(o.icon, &l));
                        row.indent = if want.is_empty() { 16.0 * o.depth.min(6) as f32 } else { 0.0 };
                        row.compact = true;
                        row.selected = sel.as_deref() == Some(o.id.as_str());
                        row
                    })
                    .collect();
                (shown, rows)
            });
            if shown.is_empty() {
                k.note(f, Icon::Search, l.info, "No object has that name.");
                return;
            }
            tapped = k.group(f, "##objrows", rows).map(|i| shown[i]);
            f.reserve(k.col, space::L);
        });
        if let Some(i) = tapped {
            if let Some(id) = self.editor.rows.get(i).map(|o| o.id.clone()) {
                // pick it and look at it; a phone's list makes room for the view
                self.editor.select(&id);
                self.editor.frame_selected();
                if !split {
                    self.editor.panel = Panel::None;
                }
                self.haptic(0);
            }
        }
    }
}

/// A row of the More sheet: its symbol, its words, a value at the right; greyed out and inert when not `enabled`.
#[allow(clippy::too_many_arguments)]
pub(super) fn sheet_row(f: &mut Frame, k: Kit, id: &str, sym: Sym, label: &str, value: Option<&str>, danger: bool, enabled: bool) -> bool {
    let l = k.l;
    let (x, y) = f.cursor();
    let h = 54.0;
    let hit = if enabled { k.hit(f, id, x, y, k.col, h) } else { Default::default() };
    if hit.held {
        f.fill_rect(x, y, k.col, h, l.fill_pressed, radius::MEDIUM);
    }
    let ink = if !enabled {
        l.faint
    } else if danger {
        l.danger
    } else {
        l.text
    };
    f.fill_rect(x + 8.0, y + 9.0, 36.0, 36.0, if danger { l.danger.alpha(0.15) } else { l.fill }, radius::SMALL + 2.0);
    draw_sym(f, sym, x + 26.0, y + 27.0, 20.0, ink);
    k.strong(f, x + 58.0, y + 17.0, label, ink, text::HEADLINE - 1.0);
    if let Some(v) = value {
        let vw = k.width(f, v, text::BODY);
        f.draw_text(x + k.col - vw - 12.0, y + 18.0, v, l.dim, text::BODY);
    }
    f.reserve(k.col, h + 2.0);
    hit.pressed
}

/// A tip card's picture centred on (cx, cy).
fn tip_art(f: &mut Frame, art: TipArt, cx: f32, cy: f32, accent: Rgba) {
    let ink = Rgba::rgb(250, 250, 252);
    match art {
        TipArt::Look => {
            glyph::iso_cube(f, cx, cy + 8.0, 70.0, Rgba::rgb(220, 130, 80));
            glyph::glyph(f, Glyph::Rotate, cx, cy + 4.0, 110.0, ink.alpha(0.9));
            // a finger's dot
            f.fill_circle(cx + 62.0, cy + 36.0, 12.0, ink.alpha(0.85));
            f.stroke_circle(cx + 62.0, cy + 36.0, 18.0, ink.alpha(0.4), 2.0);
        }
        TipArt::Select => {
            glyph::iso_cube(f, cx, cy + 22.0, 64.0, Rgba::rgb(110, 170, 240));
            f.stroke_rect(cx - 34.0, cy - 12.0, 68.0, 70.0, Rgba::rgb(255, 170, 40), 2.0, 2.0);
            f.fill_rect(cx - 70.0, cy - 58.0, 140.0, 36.0, Rgba::rgba(20, 22, 28, 210), radius::MEDIUM);
            glyph::glyph(f, Glyph::Duplicate, cx - 44.0, cy - 40.0, 18.0, ink);
            f.icon(Icon::Trash, cx - 14.0, cy - 40.0, 18.0, Rgba::rgb(255, 130, 130));
            f.icon(Icon::Gear, cx + 16.0, cy - 40.0, 18.0, ink);
            glyph::glyph(f, Glyph::Focus, cx + 46.0, cy - 40.0, 18.0, ink);
        }
        TipArt::Tools => {
            for (i, g) in [Glyph::Move, Glyph::Rotate, Glyph::Size].iter().enumerate() {
                let x = cx - 76.0 + i as f32 * 76.0;
                f.fill_rect(x - 30.0, cy - 30.0, 60.0, 60.0, if i == 0 { accent } else { Rgba::rgba(20, 22, 28, 160) }, radius::MEDIUM);
                glyph::glyph(f, *g, x, cy, 30.0, ink);
            }
        }
        TipArt::AddPlay => {
            f.fill_rect(cx - 96.0, cy - 30.0, 80.0, 60.0, accent, radius::MEDIUM);
            f.icon(Icon::Plus, cx - 56.0, cy, 30.0, ink);
            f.fill_circle(cx + 56.0, cy, 32.0, Rgba::rgb(52, 199, 89));
            f.icon(Icon::Play, cx + 58.0, cy, 28.0, ink);
        }
    }
}

/// The on-screen controls' places: the four arrows around the pad's middle, then Jump.
fn control_rect(pad: R, jump: R, i: usize) -> R {
    let s = 50.0;
    let (cx, cy) = (pad.x + pad.w * 0.5, pad.y + pad.h * 0.5);
    match i {
        0 => R::new(cx - s * 0.5, pad.y, s, s),
        1 => R::new(pad.x, cy - s * 0.5, s, s),
        2 => R::new(cx - s * 0.5, pad.y + pad.h - s, s, s),
        3 => R::new(pad.x + pad.w - s, cy - s * 0.5, s, s),
        _ => jump,
    }
}

/// The selection's box and the handles over the picture (records from okay_view_overlay, in picture pixels).
fn draw_overlay(f: &mut Frame, rec: &[f32], v: R, sx: f32, sy: f32, tool: Tool) {
    let at = |x: f32, y: f32| (v.x + x / sx, v.y + y / sy);
    for r in rec.chunks(ffi::OKAY_VIEW_RECORD) {
        if r.len() < 5 {
            break;
        }
        let kind = r[0] as i32;
        let (x0, y0) = at(r[1], r[2]);
        let (x1, y1) = at(r[3], r[4]);
        match kind {
            ffi::OKAY_VIEW_OUTLINE => f.line(x0, y0, x1, y1, Rgba::rgb(255, 170, 40), 2.0),
            k if (ffi::OKAY_VIEW_HANDLE_X..ffi::OKAY_VIEW_HANDLE_X + 3).contains(&k) => {
                f.line(x0, y0, x1, y1, axis_color((k - ffi::OKAY_VIEW_HANDLE_X) as usize), 4.0)
            }
            k if (ffi::OKAY_VIEW_TIP_X..ffi::OKAY_VIEW_TIP_X + 3).contains(&k) => {
                let c = axis_color((k - ffi::OKAY_VIEW_TIP_X) as usize);
                if tool == Tool::Size {
                    f.fill_rect(x0 - 11.0, y0 - 11.0, 22.0, 22.0, c, 3.0);
                    f.stroke_rect(x0 - 11.0, y0 - 11.0, 22.0, 22.0, Rgba::rgb(255, 255, 255), 3.0, 2.0);
                } else {
                    f.fill_circle(x0, y0, 13.0, c);
                    f.stroke_circle(x0, y0, 13.0, Rgba::rgb(255, 255, 255), 2.0);
                }
            }
            ffi::OKAY_VIEW_CENTRE => {
                f.fill_circle(x0, y0, 6.0, Rgba::rgb(255, 255, 255));
                f.stroke_circle(x0, y0, 6.0, Rgba::rgba(0, 0, 0, 120), 1.5);
            }
            _ => {}
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_controls_sit_inside_their_pad() {
        let pad = R::new(0.0, 100.0, 150.0, 150.0);
        let jump = R::new(300.0, 150.0, 88.0, 88.0);
        for i in 0..4 {
            let r = control_rect(pad, jump, i);
            assert!(r.x >= pad.x && r.y >= pad.y && r.x + r.w <= pad.x + pad.w + 0.01 && r.y + r.h <= pad.y + pad.h + 0.01);
        }
        assert_eq!(control_rect(pad, jump, 4), jump);
        // the arrows do not overlap each other
        let up = control_rect(pad, jump, 0);
        let left = control_rect(pad, jump, 1);
        assert!(up.y + up.h <= left.y + 0.01);
        assert_eq!(CONTROLS[4].1, ["space", "space"]);
    }

    #[test]
    fn the_toolbar_and_the_floating_buttons() {
        let phone = toolbar_items(false);
        assert_eq!(phone[0], Bar::Add);
        assert!(phone.contains(&Bar::Objects) && phone.contains(&Bar::Undo) && phone.contains(&Bar::More));
        assert!(
            phone.contains(&Bar::Tool(Tool::Move)) && phone.contains(&Bar::Tool(Tool::Rotate)) && phone.contains(&Bar::Tool(Tool::Size))
        );
        // a tablet shows Objects all the time: Redo instead
        assert!(toolbar_items(true).contains(&Bar::Redo) && !toolbar_items(true).contains(&Bar::Objects));
        assert_eq!(ctx_items(false, false), [Ctx::Logic, Ctx::Duplicate, Ctx::Delete, Ctx::Settings, Ctx::Focus]);
        assert_eq!(ctx_items(true, false), [Ctx::Logic, Ctx::Duplicate, Ctx::Delete, Ctx::Focus, Ctx::Drop]);
        assert_eq!(ctx_items(true, true), [Ctx::Logic, Ctx::Duplicate, Ctx::Delete, Ctx::Focus]); // 2D: no ground to drop to
        for (split, flat) in [(false, false), (false, true), (true, false), (true, true)] {
            assert!(ctx_items(split, flat).len() <= 5);
        }
        // five buttons fit across a small phone with a margin
        const { assert!(CTX_W * 5.0 + 8.0 <= 375.0 - 16.0) };
    }

    #[test]
    fn add_groups() {
        let item = |g: &str, t: bool| AddItem { id: "x".into(), label: "X".into(), group: g.into(), template: t };
        assert_eq!(add_group(&item("Object Templates", true)), "Characters & Players");
        assert_eq!(add_group(&item("Character / Player", false)), "Characters & Players");
        assert_eq!(add_group(&item("Lights", false)), "Lights");
        assert_eq!(GROUP_ORDER[0], "Shapes");
        assert_eq!(GROUP_ORDER[1], "Characters & Players");
    }
}
