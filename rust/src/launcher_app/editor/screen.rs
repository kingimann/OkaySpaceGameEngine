//! The Editor section's drawing: the touch editor over the whole page while a project is open (the top bar, the Scene view
//! with its handles, the tool picker and Focus, Objects and Object Settings as a phone's bottom panel or a tablet's side
//! columns, Play with on-screen controls and the game's errors), the page with nothing open, the Add sheet and the New
//! project sheet. Made of the app's own widgets ([`crate::launcher_app::kit`]); every button is one call of [`super::EditorView`].
//! The owner's editor words (docs/design/editor_redesign.md): Objects, Object Settings, Part, Object Template, Position,
//! Rotation & Size.

use super::fields::{self, Kind, Value};
use super::layout::{self, Panel, R};
use super::{AddItem, Tool};
use crate::launcher_app::chrome::{split, Sheet};
use crate::launcher_app::kit::{Kit, Row, Variant};
use crate::launcher_app::nav::Section;
use crate::launcher_app::style::{self, radius, space, text, BUTTON_H};
use crate::launcher_app::App;
use crate::{ffi, json_string, Frame, Icon, Rgba, TextBox};
use std::path::PathBuf;

/// An object kind's tile colour in Objects and the Add sheet.
fn kind_color(i: Icon, l: &style::Look) -> Rgba {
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
fn axis_color(a: usize) -> Rgba {
    match a {
        0 => Rgba::rgb(235, 82, 82),
        1 => Rgba::rgb(110, 205, 90),
        _ => Rgba::rgb(78, 140, 245),
    }
}

/// The Add sheet's group order and icons (object.kinds' group names).
fn group_icon(group: &str, label: &str) -> Icon {
    match group {
        "Lights" => Icon::Light,
        "Camera" => Icon::Camera,
        "Empty" => Icon::Empty,
        "Sprites" => Icon::Sprite,
        "Object Templates" => Icon::Sparkle,
        "Nature" | "Props" | "Structures" => Icon::Cube,
        _ if label.to_ascii_lowercase().contains("sphere") => Icon::Sphere,
        _ => Icon::Cube,
    }
}
const GROUP_ORDER: [&str; 10] =
    ["Shapes", "Sprites", "Lights", "Camera", "Empty", "Object Templates", "More shapes", "Nature", "Props", "Structures"];
/// How many rows of shapes show first; the rest are under "More shapes", after the lights and the camera.
const FIRST_SHAPE_ROWS: usize = 2;

/// The keys an on-screen control holds while playing (both the letter and the arrow, as games read either).
const CONTROLS: [(&str, [&str; 2]); 5] =
    [("Up", ["w", "up"]), ("Left", ["a", "left"]), ("Down", ["s", "down"]), ("Right", ["d", "right"]), ("Jump", ["space", "space"])];

impl App {
    /// The editor fills the page: the Editor section's first page with a project open.
    pub(in crate::launcher_app) fn editor_takes_page(&self) -> bool {
        self.nav.section == Section::Editor && self.nav.page() == crate::launcher_app::nav::Page::Main && self.editor.is_open()
    }

    /// What the editor said after an action, as a toast.
    fn editor_said(&mut self) {
        if !self.editor.message.is_empty() {
            self.status = std::mem::take(&mut self.editor.message);
        }
    }

    /// Where recovery copies go: <data>/Recovery (beside the launcher's own files).
    fn recovery_dir(&self) -> PathBuf {
        self.launcher.data_dir().join("Recovery")
    }

    /// Open a project in the editor (None = an empty scene) and show the Editor.
    pub(in crate::launcher_app) fn open_in_editor(&mut self, project: Option<(String, PathBuf)>) {
        let rec = self.recovery_dir();
        let r = self.editor.open_with(project.as_ref().map(|(n, d)| (n.as_str(), d.as_path())), project.as_ref().map(|_| rec.as_path()));
        self.go(Section::Editor);
        self.haptic(0);
        if let Err(e) = r {
            self.editor.message = format!("Could not open it: {}", e.message);
            return;
        }
        if let Ok(steps) = std::env::var("OKAY_APP_EDITOR") {
            self.editor.try_steps(&steps);
        }
    }

    /// The Editor section's page in the scrolling column: what shows while nothing is open.
    pub(in crate::launcher_app) fn editor_page(&mut self, f: &mut Frame) {
        let k = self.k;
        let line = if self.editor.message.is_empty() {
            "Open one of your projects, or make a new one from a template to start building a game.".to_string()
        } else {
            self.editor.message.clone()
        };
        match k.empty(f, "##noproject", Icon::Pencil, "Nothing open", &line, Some(("New project", Icon::Plus)), Some("Choose a project")) {
            Some(0) => self.open_sheet(Sheet::NewScene),
            Some(_) => self.go(Section::Projects),
            None => {}
        }
    }

    /// The touch editor over the page at (x, y), `w` x `h`; `top` is how far the notch reaches in.
    pub(in crate::launcher_app) fn editor_screen(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, top: f32) {
        let dt = (self.now - self.editor_last_now()).clamp(0.0, 0.1) as f32;
        self.editor_set_now(self.now);
        self.editor.tick(dt);
        if self.editor.logic.is_some() && self.editor.play.is_none() {
            return self.logic_screen(f, x, y, w, h, top); // the selected object's logic (logic.rs)
        }
        let panel = if self.editor.play.is_some() { Panel::None } else { self.editor.panel };
        let mut lay = layout::layout(x, y, w, h, top, panel);
        if self.editor.play.is_some() {
            // the game gets everything under the bar
            lay.view = R::new(x, lay.view.y, w, y + h - lay.view.y);
            lay.objects = None;
            lay.settings = None;
            lay.strip = None;
        }
        let l = self.k.l;
        f.fill_rect(x, y, w, h, l.page, 0.0);
        self.editor_view(f, lay.view, dt);
        if let Some(r) = lay.objects {
            self.editor_objects(f, r, lay.split);
        }
        if let Some(r) = lay.settings {
            self.editor_settings(f, r, lay.split);
        }
        if let Some(r) = lay.strip {
            self.editor_strip(f, r);
        }
        self.editor_bar(f, lay.bar, lay.split);
        self.editor_said();
    }

    fn editor_last_now(&self) -> f64 {
        if self.editor.last_now > 0.0 {
            self.editor.last_now
        } else {
            self.now
        }
    }
    fn editor_set_now(&mut self, now: f64) {
        self.editor.last_now = now;
    }

    // ---- the top bar -------------------------------------------------------------------------------------------------------

    fn editor_bar(&mut self, f: &mut Frame, r: R, split: bool) {
        let k = self.k;
        let l = k.l;
        f.fill_rect(r.x, r.y - 200.0, r.w, r.h + 200.0, l.page, 0.0); // also under the notch
        f.fill_rect(r.x, r.y + r.h - 1.0, r.w, 1.0, l.line, 0.0);
        let cy = r.y + r.h * 0.5;
        let playing = self.editor.play.is_some();
        // Back: leave the project (asks first when there is unsaved work)
        if k.icon_button(f, "##edback", r.x + 28.0, cy, 44.0, Icon::ChevronLeft, l.text, None, !playing) {
            if self.editor.unsaved {
                self.editor.confirm_close = true;
            } else {
                self.editor.close();
            }
            return;
        }
        // the buttons at the right, from the edge in
        let mut bx = r.x + r.w - 30.0;
        let mut pressed: Option<&str> = None;
        // Play / Stop
        if playing {
            // Stop: a square on red
            let hit = k.hit(f, "##edplay", bx - 22.0, cy - 22.0, 44.0, 44.0);
            f.fill_circle(bx, cy, if hit.held { 21.0 } else { 22.0 }, l.danger);
            f.fill_rect(bx - 7.0, cy - 7.0, 14.0, 14.0, l.on_accent, 2.5);
            if hit.pressed {
                pressed = Some("stop");
            }
        } else if k.icon_button(f, "##edplay", bx, cy, 44.0, Icon::Play, l.on_accent, Some(l.success), true) {
            pressed = Some("play");
        }
        bx -= 48.0;
        if !playing {
            let tools: [(&str, Icon, bool); 4] = [
                ("save", Icon::Save, self.editor.project.is_some()),
                ("redo", Icon::Redo, self.editor.can_redo),
                ("undo", Icon::Undo, self.editor.can_undo),
                ("add", Icon::Plus, split),
            ];
            for (id, icon, on) in tools {
                if id == "add" && !split {
                    continue;
                }
                let c = if id == "save" && self.editor.unsaved { l.accent } else { l.text };
                if k.icon_button(f, &format!("##ed{}", id), bx, cy, 44.0, icon, c, None, on) {
                    pressed = Some(id);
                }
                bx -= 46.0;
            }
        }
        // the project's name and whether it is saved
        let tx = r.x + 54.0;
        let tw = (bx + 20.0 - tx).max(40.0);
        let name = self.editor.project.as_ref().map(|(n, _)| n.clone()).unwrap_or_else(|| "Empty scene".into());
        let title = style::fit(&name, tw, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, tx, cy - 17.0, &title, l.text, text::HEADLINE);
        let (state, sc) = if playing {
            ("Playing", l.success)
        } else if self.editor.project.is_none() {
            ("Not in a project", l.dim)
        } else if self.editor.unsaved {
            ("Not saved", l.warning)
        } else {
            ("Saved", l.dim)
        };
        f.fill_circle(tx + 4.0, cy + 12.0, 3.5, sc);
        f.draw_text(tx + 12.0, cy + 4.0, state, l.dim, text::CAPTION);
        match pressed {
            Some("play") => {
                if self.editor.play_start() {
                    self.haptic(0);
                }
            }
            Some("stop") => {
                self.editor.play_stop();
                self.haptic(0);
            }
            Some("save") => {
                self.editor.save();
            }
            Some("undo") => {
                self.editor.undo();
            }
            Some("redo") => {
                self.editor.redo();
            }
            Some("add") => self.open_add_sheet(),
            _ => {}
        }
    }

    fn open_add_sheet(&mut self) {
        self.editor.read_add_items();
        self.open_sheet(Sheet::AddObject);
    }

    // ---- the Scene view ----------------------------------------------------------------------------------------------------

    fn editor_view(&mut self, f: &mut Frame, v: R, dt: f32) {
        let k = self.k;
        let playing = self.editor.play.is_some();
        // the controls drawn on the view (their presses are not taps on the scene)
        let tools = R::new(v.x + 12.0, v.y + 12.0, 3.0 * 76.0, 38.0);
        let focus = R::new(v.x + v.w - 104.0, v.y + v.h - 52.0, 92.0, 40.0);
        let pad = R::new(v.x + 12.0, v.y + v.h - 162.0, 150.0, 150.0);
        let jump = R::new(v.x + v.w - 100.0, v.y + v.h - 100.0, 88.0, 88.0);
        let logic = super::logic::logic_button_rect(v);
        let mut controls: Vec<R> = if playing { vec![pad, jump] } else { vec![tools, focus] };
        if !playing && self.editor.selected.is_some() {
            controls.push(logic);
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
        } else if !blocked {
            // the fingers: orbit, slide, pinch, tap, double tap, a handle's drag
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
            let (pixels, version) = self.editor.picture(pw, ph);
            let pic = crate::Picture::Pixels { key: "##sceneview", rgba: pixels, width: pw, height: ph, version };
            f.image(pic, v.x, v.y, v.w, v.h, 0.0);
        }
        let overlay = std::mem::take(&mut self.editor.overlay);
        f.clipped(v.x, v.y, v.w, v.h, |f| draw_overlay(f, &overlay, v, sx, sy, self.editor.tool));
        self.editor.overlay = overlay;
        if playing {
            self.editor_play_controls(f, v, pad, jump);
        } else {
            self.editor_view_controls(f, v, tools, focus);
            self.logic_entry(f, logic);
        }
        if self.editor.confirm_close {
            self.editor_close_question(f, v);
        } else if self.editor.recovered > 0 && !playing {
            self.editor_recovered_question(f, v);
        }
    }

    fn editor_view_controls(&mut self, f: &mut Frame, v: R, tools: R, focus: R) {
        let k = self.k;
        let l = k.l;
        // Move / Rotate / Size
        f.fill_rect(tools.x, tools.y, tools.w, tools.h, Rgba::rgba(20, 22, 28, 190), radius::PILL);
        let sw = tools.w / 3.0;
        for (i, t) in Tool::ALL.iter().enumerate() {
            let sx = tools.x + sw * i as f32;
            let on = self.editor.tool == *t;
            let hit = k.hit(f, &format!("##tool{}", i), sx, tools.y, sw, tools.h);
            if on {
                f.fill_rect(sx + 3.0, tools.y + 3.0, sw - 6.0, tools.h - 6.0, l.accent, radius::PILL);
            } else if hit.held {
                f.fill_rect(sx + 3.0, tools.y + 3.0, sw - 6.0, tools.h - 6.0, Rgba::rgba(255, 255, 255, 40), radius::PILL);
            }
            let lw = k.width(f, t.label(), text::BODY - 1.0);
            let c = if on { l.on_accent } else { Rgba::rgb(235, 236, 240) };
            k.strong(f, sx + (sw - lw) * 0.5, tools.y + 10.0, t.label(), c, text::BODY - 1.0);
            if hit.pressed && !on {
                self.editor.tool = *t;
                self.editor.stale();
                self.haptic(0);
            }
        }
        // Focus: look at the selected object (nothing selected: everything)
        let label = if self.editor.selected.is_some() { "Focus" } else { "Show all" };
        let hit = k.hit(f, "##focus", focus.x, focus.y, focus.w, focus.h);
        f.fill_rect(focus.x, focus.y, focus.w, focus.h, Rgba::rgba(20, 22, 28, if hit.held { 230 } else { 190 }), radius::PILL);
        let lw = k.width(f, label, text::BODY - 1.0);
        k.strong(f, focus.x + (focus.w - lw) * 0.5, focus.y + 11.0, label, Rgba::rgb(235, 236, 240), text::BODY - 1.0);
        if hit.pressed {
            self.editor.frame_selected();
        }
        if self.editor.rows.is_empty() {
            let msg = "Your scene is empty. Press Add to put something in it.";
            let pw = (v.w - 48.0).min(300.0);
            let ph = k.para_height(f, msg, text::BODY, pw);
            let (bx, by) = (v.x + (v.w - pw) * 0.5, v.y + v.h * 0.45);
            f.fill_rect(bx - 14.0, by - 12.0, pw + 28.0, ph + 24.0, Rgba::rgba(20, 22, 28, 170), radius::MEDIUM);
            k.para_at(f, bx, by, msg, text::BODY, Rgba::rgb(240, 240, 244), pw, true);
        }
    }

    fn editor_play_controls(&mut self, f: &mut Frame, v: R, pad: R, jump: R) {
        let k = self.k;
        let (px, py, down) = f.pointer();
        for (i, (label, _)) in CONTROLS.iter().enumerate() {
            let r = control_rect(pad, jump, i);
            let held = down && r.contains(px, py);
            let _ = k.hit(f, &format!("##pc{}", i), r.x, r.y, r.w, r.h);
            f.fill_circle(r.x + r.w * 0.5, r.y + r.h * 0.5, r.w * 0.5, Rgba::rgba(20, 22, 28, if held { 220 } else { 140 }));
            if i == 4 {
                let lw = k.width(f, label, text::BODY);
                k.strong(f, r.x + (r.w - lw) * 0.5, r.y + r.h * 0.5 - 9.0, label, Rgba::rgb(240, 240, 244), text::BODY);
            } else {
                let icon = [Icon::ArrowUp, Icon::ChevronLeft, Icon::ArrowUp, Icon::ChevronRight][i];
                let (cx, cy) = (r.x + r.w * 0.5, r.y + r.h * 0.5);
                if i == 2 {
                    // down: the up arrow, turned by drawing a V
                    f.line(cx - 8.0, cy - 4.0, cx, cy + 5.0, Rgba::rgb(240, 240, 244), 2.5);
                    f.line(cx, cy + 5.0, cx + 8.0, cy - 4.0, Rgba::rgb(240, 240, 244), 2.5);
                } else {
                    f.icon(icon, cx, cy, 22.0, Rgba::rgb(240, 240, 244));
                }
            }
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
                self.editor.close();
            }
        } else if k.button_at(f, "##cq1", x0 + bw + space::S, y, bw, BUTTON_H, "Don't save", None, Variant::Destructive, true) {
            self.editor.close();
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

    // ---- the phone's strip -------------------------------------------------------------------------------------------------

    fn editor_strip(&mut self, f: &mut Frame, r: R) {
        let k = self.k;
        let l = k.l;
        f.fill_rect(r.x, r.y, r.w, r.h, l.elevated, 0.0);
        f.fill_rect(r.x, r.y, r.w, 1.0, l.line, 0.0);
        let items: [(Icon, &str, Panel); 3] =
            [(Icon::Cube, "Objects", Panel::Objects), (Icon::Gear, "Object Settings", Panel::Settings), (Icon::Plus, "Add", Panel::None)];
        let bw = (r.w - 16.0) / 3.0;
        for (i, (icon, label, panel)) in items.iter().enumerate() {
            let bx = r.x + 8.0 + bw * i as f32;
            let open = *panel != Panel::None && self.editor.panel == *panel;
            let hit = k.hit(f, &format!("##strip{}", i), bx, r.y + 4.0, bw, r.h - 8.0);
            if open || hit.held {
                f.fill_rect(bx + 3.0, r.y + 6.0, bw - 6.0, r.h - 12.0, if open { l.tonal } else { l.fill_pressed }, radius::MEDIUM);
            }
            let c = if open || i == 2 { l.accent } else { l.text };
            let lw = k.width(f, label, text::BODY - 1.0);
            let total = 20.0 + 6.0 + lw;
            let cx = bx + (bw - total) * 0.5;
            f.icon(*icon, cx + 10.0, r.y + r.h * 0.5, 18.0, c);
            k.strong(f, cx + 26.0, r.y + r.h * 0.5 - 9.0, label, c, text::BODY - 1.0);
            if hit.pressed {
                self.haptic(0);
                if *panel == Panel::None {
                    self.open_add_sheet();
                } else {
                    self.editor.panel = if open { Panel::None } else { *panel };
                }
            }
        }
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
        let has_sel = self.editor.selected.is_some();
        // Duplicate and Delete the selected object
        let mut act = None;
        if k.icon_button(f, "##objdel", r.x + r.w - pad - 20.0, r.y + 24.0, 40.0, Icon::Trash, l.danger, None, has_sel) {
            act = Some(1);
        }
        let dw = k.width(f, "Duplicate", text::BODY - 1.0) + 20.0;
        if k.button_at(f, "##objdup", r.x + r.w - pad - 44.0 - dw, r.y + 8.0, dw, 34.0, "Duplicate", None, Variant::Plain, has_sel) {
            act = Some(0);
        }
        let mut tapped = None;
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 48.0);
        f.scroll("##objects_list", k.col + 8.0 + 2.0 * child_pad, r.h - 52.0, |f| {
            if n == 0 {
                k.note(f, Icon::Info, l.info, "No objects yet. Press Add.");
                return;
            }
            let rows: Vec<Row> = self
                .editor
                .rows
                .iter()
                .map(|o| {
                    let mut row = Row::new(o.name.clone()).icon(o.icon, kind_color(o.icon, &l));
                    row.indent = 16.0 * o.depth.min(6) as f32;
                    row.compact = true;
                    row.selected = self.editor.selected.as_deref() == Some(o.id.as_str());
                    row
                })
                .collect();
            tapped = k.group(f, "##objrows", &rows);
            f.reserve(k.col, space::L);
        });
        match act {
            Some(0) => {
                self.editor.duplicate_selected();
            }
            Some(_) => {
                self.editor.delete_selected();
            }
            None => {}
        }
        if let Some(i) = tapped {
            if let Some(id) = self.editor.rows.get(i).map(|o| o.id.clone()) {
                self.editor.select(&id);
                self.haptic(0);
            }
        }
    }

    // ---- Object Settings ---------------------------------------------------------------------------------------------------

    fn editor_settings(&mut self, f: &mut Frame, r: R, split: bool) {
        let l = self.k.l;
        f.fill_rect(r.x, r.y, r.w, r.h, if split { l.page.mix(l.card, 0.5) } else { l.elevated }, 0.0);
        f.fill_rect(r.x, r.y, if split { 1.0 } else { r.w }, if split { r.h } else { 1.0 }, l.line, 0.0);
        let pad = 12.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        k.strong(f, r.x + pad, r.y + 14.0, "Object Settings", l.text, text::HEADLINE);
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 44.0);
        f.scroll("##settings_body", k.col + 8.0 + 2.0 * child_pad, r.h - 48.0, |f| {
            if self.editor.inspected.is_none() {
                k.note(f, Icon::Info, l.info, "Tap an object in the scene or in Objects to change it here.");
                return;
            }
            self.settings_body(f, k);
            f.reserve(k.col, space::XXL);
        });
    }

    /// Object Settings' rows (inside its scrolling area).
    fn settings_body(&mut self, f: &mut Frame, k: Kit) {
        let l = k.l;
        let Some(o) = self.editor.inspected.clone() else { return };
        // the name and whether it is active
        k.label(f, "Name");
        let tb = self.editor.fields.entry("name".into()).or_insert_with(|| TextBox::with(128, &o.name));
        f.next_width(k.col);
        if f.input("##objname", "Name", tb, false) {
            let t = tb.text();
            self.editor.rename(&t);
        }
        f.reserve(k.col, space::S);
        let mut active = o.active;
        if f.checkbox("Active (shown and running in the game)", &mut active) {
            self.editor.set_active(active);
        }
        // Position, Rotation & Size
        k.section(f, "Position, Rotation & Size", None);
        let rows = [("Position", o.position), ("Rotation", o.rotation), ("Size", o.size)];
        for (i, (label, v)) in rows.iter().enumerate() {
            if let Some(n) = self.number_row(f, k, &format!("t{}", i), label, v, &["X", "Y", "Z"]) {
                self.editor.set_transform(i, [n[0], n[1], n[2]]);
            }
        }
        // the Parts
        for (pi, part) in o.parts.iter().enumerate() {
            let (x, y) = f.cursor();
            let title = fields::spaced(&part.kind);
            k.section(f, &title, None);
            if k.icon_button(f, &format!("##rmpart{}", pi), x + k.col - 20.0, y + space::XL + 10.0, 40.0, Icon::Trash, l.dim, None, true) {
                self.editor.remove_part(&part.kind, part.index);
                return;
            }
            if part.props.is_empty() {
                k.label(f, "Nothing to change here.");
            }
            for prop in &part.props {
                let key = format!("p{}.{}", pi, prop.schema.name);
                let path = part.path(&prop.schema.name);
                if prop.schema.read_only || matches!(prop.schema.kind, Kind::Shown) {
                    let shown = match &prop.value {
                        Value::Text(t) if !t.is_empty() => t.clone(),
                        Value::Numbers(n) => n.iter().map(|v| fields::fmt_num(*v)).collect::<Vec<_>>().join(", "),
                        Value::Bool(b) => if *b { "Yes" } else { "No" }.to_string(),
                        _ => "None".to_string(),
                    };
                    k.label(f, &prop.schema.label);
                    let (x, y) = f.cursor();
                    let t = style::fit(&shown, k.col - 8.0, |s| f.measure(s, text::BODY).0);
                    f.draw_text(x + 4.0, y, &t, l.dim, text::BODY);
                    f.reserve(k.col, text::BODY * 1.5 + space::S);
                    continue;
                }
                match (&prop.schema.kind, &prop.value) {
                    (Kind::Bool, Value::Bool(b)) => {
                        let mut on = *b;
                        if f.checkbox(&prop.schema.label, &mut on) {
                            self.editor.set_property(&path, if on { "true" } else { "false" });
                        }
                        f.reserve(k.col, space::XS);
                    }
                    (Kind::Choice(options), Value::Text(raw)) => {
                        k.label(f, &prop.schema.label);
                        let (x, y) = f.cursor();
                        // the value is the option's name, or its number when the type has no names for its values
                        let now = match raw.parse::<usize>() {
                            Ok(n) if n < options.len() && !options.contains(raw) => &options[n],
                            _ => raw,
                        };
                        let label = format!("{}  \u{203a}", now);
                        if k.button_at(f, &format!("##ch{}", key), x, y, k.col, 44.0, &label, None, Variant::Secondary, true) {
                            let i = options.iter().position(|o| o == now).map(|i| (i + 1) % options.len()).unwrap_or(0);
                            self.editor.set_property(&path, &json_string(&options[i]));
                        }
                        f.reserve(k.col, 44.0 + space::S);
                    }
                    (Kind::Text, Value::Text(now)) => {
                        k.label(f, &prop.schema.label);
                        let tb = self.editor.fields.entry(key.clone()).or_insert_with(|| TextBox::with(256, now));
                        f.next_width(k.col);
                        if f.input(&format!("##tx{}", key), &prop.schema.label, tb, false) {
                            let t = tb.text();
                            self.editor.set_property(&path, &json_string(&t));
                        }
                        f.reserve(k.col, space::S);
                    }
                    (kind, Value::Numbers(n)) => {
                        let names: &[&str] = match kind {
                            Kind::Color => &["R", "G", "B", "A"],
                            Kind::Vector(_) => &["X", "Y", "Z", "W"],
                            _ => &[""],
                        };
                        let names = &names[..n.len().min(names.len())];
                        if let Some(v) = self.number_row(f, k, &key, &prop.schema.label, n, names) {
                            let v = match prop.schema.range {
                                Some((lo, hi)) if n.len() == 1 => vec![v[0].clamp(lo, hi)],
                                _ => v,
                            };
                            let value = fields::numbers_json(kind, &v);
                            self.editor.set_property(&path, &value);
                        }
                        if *kind == Kind::Color && n.len() >= 3 {
                            // a swatch of the colour under its fields
                            let (x, y) = f.cursor();
                            let c = |v: f64| (v.clamp(0.0, 1.0) * 255.0).round() as u8;
                            f.fill_rect(x + 2.0, y - 4.0, k.col - 4.0, 10.0, Rgba::rgb(c(n[0]), c(n[1]), c(n[2])), radius::SMALL);
                            f.reserve(k.col, 12.0);
                        }
                    }
                    _ => {}
                }
            }
        }
        // Add Part
        f.reserve(k.col, space::L);
        let open = self.editor.adding_part;
        if k.button(
            f,
            "##addpart",
            if open { "Close the list" } else { "Add Part" },
            if open { None } else { Some(Icon::Plus) },
            Variant::Secondary,
        ) {
            self.editor.adding_part = !open;
            if !open {
                self.editor.read_part_types();
                self.editor.part_search = Some(TextBox::new(64));
            }
        }
        if self.editor.adding_part {
            let search = self.editor.part_search.get_or_insert_with(|| TextBox::new(64));
            f.next_width(k.col);
            f.input("##partsearch", "Search Parts", search, false);
            let want = search.text().to_ascii_lowercase();
            f.reserve(k.col, space::S);
            let shown: Vec<&super::PartType> = self
                .editor
                .part_types
                .iter()
                .filter(|t| {
                    want.is_empty() || t.name.to_ascii_lowercase().contains(&want) || t.category.to_ascii_lowercase().contains(&want)
                })
                .take(60)
                .collect();
            let rows: Vec<Row> = shown
                .iter()
                .map(|t| {
                    let mut r = Row::new(fields::spaced(&t.name));
                    if !t.category.is_empty() {
                        r = r.sub(t.category.clone());
                    }
                    r
                })
                .collect();
            let names: Vec<String> = shown.iter().map(|t| t.name.clone()).collect();
            if rows.is_empty() {
                k.label(f, "No Part has that name.");
            } else if let Some(i) = k.group(f, "##partrows", &rows) {
                self.editor.add_part(&names[i]);
            }
        }
    }

    /// A row of number fields: `label` over them, each with its axis letter. The new numbers when one was typed and reads as
    /// a number.
    fn number_row(&mut self, f: &mut Frame, k: Kit, key: &str, label: &str, v: &[f64], names: &[&str]) -> Option<Vec<f64>> {
        let l = k.l;
        let n = names.len().max(1).min(v.len());
        k.label(f, label);
        let (x, y) = f.cursor();
        let gap = 6.0;
        let fw = ((k.col - gap * (n as f32 - 1.0)) / n as f32).floor();
        let mut changed = None;
        let mut bottom = y;
        for i in 0..n {
            let fx = x + (fw + gap) * i as f32;
            let tag = names.get(i).copied().unwrap_or("");
            let tag_w = if tag.is_empty() { 0.0 } else { 16.0 };
            if !tag.is_empty() {
                let c = if names.len() >= 3 && i < 3 && tag != "R" && tag != "G" && tag != "B" { axis_color(i) } else { l.dim };
                f.draw_text(fx + 2.0, y + 13.0, tag, c, text::CAPTION + 0.5);
            }
            let fkey = format!("{}.{}", key, i);
            let tb = self.editor.fields.entry(fkey.clone()).or_insert_with(|| TextBox::with(32, &fields::fmt_num(v[i])));
            f.set_cursor(fx + tag_w, y);
            f.next_width(fw - tag_w);
            if f.input(&format!("##{}", fkey), "0", tb, false) {
                if let Some(num) = fields::parse_num(&tb.text()) {
                    let mut all = v.to_vec();
                    all[i] = num;
                    // the other fields as they are typed now (they may hold a change not sent yet)
                    for (j, slot) in all.iter_mut().enumerate().take(n) {
                        if j != i {
                            if let Some(other) =
                                self.editor.fields.get(&format!("{}.{}", key, j)).and_then(|t| fields::parse_num(&t.text()))
                            {
                                *slot = other;
                            }
                        }
                    }
                    changed = Some(all);
                }
            }
            let (_, after) = f.cursor();
            bottom = bottom.max(after);
        }
        f.set_cursor(x, bottom.max(y + 46.0) + space::S);
        f.reserve(0.0, 0.0);
        changed
    }

    // ---- the Add sheet -----------------------------------------------------------------------------------------------------

    /// Sheet::AddObject's body: the shapes, lights, the camera, sprites and the project's Object Templates, as tiles by group.
    pub(in crate::launcher_app) fn editor_add_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if !self.editor.is_open() {
            k.note(f, Icon::Info, k.l.info, "Open a project first.");
            return false;
        }
        if self.editor.add_items.is_empty() {
            self.editor.read_add_items();
        }
        let cols = if k.col >= 420.0 { 4 } else { 3 };
        let first_shapes = cols * FIRST_SHAPE_ROWS;
        let mut shapes = 0;
        let all: Vec<AddItem> = self
            .editor
            .add_items
            .iter()
            .map(|i| {
                let mut i = i.clone();
                if i.group == "Shapes" {
                    shapes += 1;
                    if shapes > first_shapes {
                        i.group = "More shapes".into();
                    }
                }
                i
            })
            .collect();
        let tw = split(k.col, cols);
        let th = 92.0;
        let mut chosen: Option<AddItem> = None;
        let mut groups: Vec<&str> = GROUP_ORDER.iter().copied().filter(|g| all.iter().any(|i| i.group == *g)).collect();
        for i in &all {
            if !groups.contains(&i.group.as_str()) {
                groups.push(i.group.as_str());
            }
        }
        let groups: Vec<String> = groups.into_iter().map(str::to_string).collect();
        for g in &groups {
            let title = if g == "Object Templates" { "Object Templates (from this project)" } else { g.as_str() };
            k.section(f, title, None);
            let items: Vec<&AddItem> = all.iter().filter(|i| &i.group == g).collect();
            let (x, y) = f.cursor();
            for (i, item) in items.iter().enumerate() {
                let (cx, cy) = (x + (i % cols) as f32 * (tw + space::S), y + (i / cols) as f32 * (th + space::S));
                let hit = k.hit(f, &format!("##add{}{}", g, i), cx, cy, tw, th);
                k.card(f, cx, cy, tw, th, hit.held);
                let icon = group_icon(&item.group, &item.label);
                k.tile(f, cx + (tw - 38.0) * 0.5, cy + 12.0, 38.0, icon, kind_color(icon, &k.l));
                let label = style::fit(&item.label, tw - 12.0, |s| f.measure(s, text::BODY - 1.0).0);
                let lw = k.width(f, &label, text::BODY - 1.0);
                k.strong(f, cx + (tw - lw) * 0.5, cy + 62.0, &label, k.l.text, text::BODY - 1.0);
                if hit.pressed {
                    chosen = Some((*item).clone());
                }
            }
            f.reserve(k.col, items.len().div_ceil(cols) as f32 * (th + space::S));
        }
        if !groups.iter().any(|g| g == "Object Templates") {
            f.reserve(k.col, space::S);
            k.note(f, Icon::Info, k.l.info, "Object Templates you save in this project show here too.");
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

    // ---- the New project sheet ---------------------------------------------------------------------------------------------

    /// Sheet::NewScene's body: a name and a template, then the project is made on this device and opened.
    pub(in crate::launcher_app) fn new_project_sheet(&mut self, f: &mut Frame) -> bool {
        let k = self.k;
        if self.editor.templates.is_empty() {
            self.editor.templates = crate::templates();
        }
        k.label(f, "Name");
        let name = self.editor.new_name.get_or_insert_with(|| TextBox::with(64, "My Game"));
        f.next_width(k.col);
        f.input("##newname", "My Game", name, false);
        f.reserve(k.col, space::M);
        k.label(f, "Start from");
        let all = self.editor.all_templates;
        let rows: Vec<(usize, Row)> = self
            .editor
            .templates
            .iter()
            .enumerate()
            .filter(|(_, t)| all || t.starter)
            .map(|(i, t)| {
                let icon = if t.title.contains("2D") {
                    Icon::Sprite
                } else if t.title == "Empty" {
                    Icon::Empty
                } else {
                    Icon::Cube
                };
                let mut r = Row::new(t.title.clone()).icon(icon, kind_color(icon, &k.l)).sub(t.blurb.clone());
                r.selected = self.editor.new_template == i;
                if r.selected {
                    r = r.badge("Chosen", k.l.accent);
                }
                (i, r)
            })
            .collect();
        let only: Vec<Row> = rows.iter().map(|(_, r)| r.clone()).collect();
        if let Some(i) = k.group(f, "##templates", &only) {
            self.editor.new_template = rows[i].0;
            self.haptic(0);
        }
        if !all && k.button(f, "##alltpl", "More templates", None, Variant::Plain) {
            self.editor.all_templates = true;
        }
        f.reserve(k.col, space::S);
        let title = self.editor.templates.get(self.editor.new_template).map(|t| t.title.clone());
        let wanted = self.editor.new_name.as_ref().map(|t| t.text()).unwrap_or_default();
        let ready = !wanted.trim().is_empty();
        if k.button_ex(f, "##create", "Make the project", Some(Icon::Plus), Variant::Primary, ready) {
            match self.launcher.create_project(wanted.trim(), title.as_deref()) {
                Ok(dir) => {
                    let name = dir.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_else(|| wanted.trim().to_string());
                    self.open_in_editor(Some((name.clone(), dir)));
                    self.status = format!("Made {}.", name);
                    return true;
                }
                Err(e) => self.status = format!("Could not make it: {}", e.message),
            }
        }
        k.button(f, "##cancelnew", "Cancel", None, Variant::Plain)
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
                    f.fill_rect(x0 - 9.0, y0 - 9.0, 18.0, 18.0, c, 3.0);
                    f.stroke_rect(x0 - 9.0, y0 - 9.0, 18.0, 18.0, Rgba::rgb(255, 255, 255), 3.0, 2.0);
                } else {
                    f.fill_circle(x0, y0, 11.0, c);
                    f.stroke_circle(x0, y0, 11.0, Rgba::rgb(255, 255, 255), 2.0);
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
    fn groups_and_icons() {
        assert_eq!(group_icon("Lights", "Point Light"), Icon::Light);
        assert_eq!(group_icon("Shapes", "Sphere"), Icon::Sphere);
        assert_eq!(group_icon("Shapes", "Cube"), Icon::Cube);
        assert_eq!(group_icon("Object Templates", "Goblin"), Icon::Sparkle);
        assert_eq!(GROUP_ORDER[0], "Shapes");
    }
}
