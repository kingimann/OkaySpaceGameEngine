//! Object Settings, made simple for a finger: the common things first (Name; Colour as swatches; Position, Size and Turn as
//! numbers with − and + buttons that can also be dragged sideways or tapped to type; Physics and Shown in the game as
//! switches), then everything else under "More settings" (Rotation & Size on each axis, every Part with its values, choice
//! values as a picker list, Add Part). Every change is one command of the editor (`object.rename`, `object.set_active`,
//! `transform.set`, `component.set`, `component.add` / `component.remove`): [`super::fields`] reads and writes the values,
//! this file only draws them. The owner's editor words (docs/design/editor_redesign.md): Object Settings, Part, Position,
//! Rotation & Size.

use super::fields::{self, Kind, Stepper, Value};
use super::layout::{Panel, R};
use super::screen::axis_color;
use super::{Choice, Scrub};
use crate::launcher_app::chrome::Sheet;
use crate::launcher_app::kit::{Kit, Row, Variant};
use crate::launcher_app::style::{self, radius, space, text};
use crate::launcher_app::App;
use crate::{json_string, Frame, Icon, Rgba, TextBox};

/// How far a finger moves on a number before it is a drag, not a tap (points).
const SCRUB_SLOP: f32 = 6.0;

impl App {
    pub(super) fn editor_settings(&mut self, f: &mut Frame, r: R, split: bool) {
        let l = self.k.l;
        f.fill_rect(r.x, r.y, r.w, r.h, if split { l.page.mix(l.card, 0.5) } else { l.elevated }, 0.0);
        f.fill_rect(r.x, r.y, if split { 1.0 } else { r.w }, if split { r.h } else { 1.0 }, l.line, 0.0);
        let pad = 12.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        k.strong(f, r.x + pad, r.y + 14.0, "Object Settings", l.text, text::HEADLINE);
        if !split && k.icon_button(f, "##setclose", r.x + r.w - pad - 18.0, r.y + 24.0, 40.0, Icon::Close, l.dim, Some(l.fill), true) {
            self.editor.panel = Panel::None;
            self.editor.typing = None;
        }
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 48.0);
        f.scroll("##settings_body", k.col + 8.0 + 2.0 * child_pad, r.h - 52.0, |f| {
            if self.editor.inspected.is_none() {
                k.note(f, Icon::Info, l.info, "Tap an object in the scene or in Objects to change it here.");
                return;
            }
            self.settings_simple(f, k);
            f.reserve(k.col, space::S);
            let more = self.editor.more_settings;
            if k.button(f, "##moresettings", if more { "Fewer settings" } else { "More settings" }, None, Variant::Secondary) {
                self.editor.more_settings = !more;
                self.editor.adding_part = false;
            }
            if self.editor.more_settings {
                self.settings_more(f, k);
            }
            f.reserve(k.col, space::XXL);
        });
    }

    /// The common things, first.
    fn settings_simple(&mut self, f: &mut Frame, k: Kit) {
        let l = k.l;
        let Some(o) = self.editor.inspected.clone() else { return };
        k.label(f, "Name");
        let tb = self.editor.fields.entry("name".into()).or_insert_with(|| TextBox::with(128, &o.name));
        f.next_width(k.col);
        if f.input("##objname", "Name", tb, false) {
            let t = tb.text();
            self.editor.rename(&t);
        }
        f.reserve(k.col, space::S);
        if self.editor.is_2d {
            self.settings_2d(f, k); // picture, flip, layer, order, Solid and Falls, animation; a tile map's painting
        }
        // Colour: swatches
        if let Some((path, c)) = fields::main_colour(&o) {
            k.label(f, "Colour");
            let (x, y) = f.cursor();
            let per_row = if k.col >= 380.0 { 12 } else { 6 };
            let gap = 8.0;
            let d = ((k.col - gap * (per_row as f32 - 1.0)) / per_row as f32).min(48.0);
            let marked = fields::swatch_of(c);
            let mut chosen = None;
            for (i, (_, rgb)) in fields::SWATCHES.iter().enumerate() {
                let (sx, sy) = (x + (i % per_row) as f32 * (d + gap), y + (i / per_row) as f32 * (d + gap));
                let hit = k.hit(f, &format!("##sw{}", i), sx, sy, d, d);
                let rr = d * 0.5 - if hit.held { 3.0 } else { 0.0 };
                f.fill_circle(sx + d * 0.5, sy + d * 0.5, rr, Rgba::rgb(rgb[0], rgb[1], rgb[2]));
                f.stroke_circle(sx + d * 0.5, sy + d * 0.5, rr, l.line, 1.0);
                if marked == Some(i) {
                    f.stroke_circle(sx + d * 0.5, sy + d * 0.5, d * 0.5 + 3.0, l.accent, 3.0);
                    let ink =
                        if rgb.iter().map(|v| *v as u32).sum::<u32>() > 450 { Rgba::rgb(30, 30, 34) } else { Rgba::rgb(255, 255, 255) };
                    f.icon(Icon::Check, sx + d * 0.5, sy + d * 0.5, d * 0.42, ink);
                }
                if hit.pressed {
                    chosen = Some(*rgb);
                }
            }
            let rows = fields::SWATCHES.len().div_ceil(per_row);
            f.reserve(k.col, rows as f32 * (d + gap) + space::XS);
            if marked.is_none() {
                // its own colour, none of the swatches: shown beside the words, so it is not lost
                let cc = |v: f64| (v.clamp(0.0, 1.0) * 255.0).round() as u8;
                let (x, y) = f.cursor();
                f.fill_rect(x + 2.0, y, 28.0, 20.0, Rgba::rgb(cc(c[0]), cc(c[1]), cc(c[2])), radius::SMALL);
                f.draw_text(x + 38.0, y + 1.0, "Its colour now (More settings changes it exactly)", l.dim, text::CAPTION + 0.5);
                f.reserve(k.col, 26.0);
            }
            if let Some(rgb) = chosen {
                self.editor.set_property(&path, &fields::swatch_json(rgb, c[3]));
                self.haptic(0);
            }
        }
        // Position, Size, Turn
        k.section(f, "Position", None);
        for (i, axis) in ["X", "Y", "Z"].iter().enumerate() {
            if let Some(v) = self.stepper(f, k, &format!("pos{}", i), axis, axis_color(i), o.position[i], fields::POSITION_STEP) {
                let mut p = o.position;
                p[i] = v;
                self.editor.set_transform(0, p);
                self.editor.fields.clear(); // the typed fields show the new numbers
            }
        }
        k.section(f, "Size", None);
        match fields::uniform_size(&o.size) {
            Some(s) => {
                if let Some(v) = self.stepper(f, k, "size", "All", l.dim, s, fields::SIZE_STEP) {
                    self.editor.set_transform(2, [v, v, v]);
                    self.editor.fields.clear();
                }
            }
            None => {
                for (i, axis) in ["X", "Y", "Z"].iter().enumerate() {
                    if let Some(v) = self.stepper(f, k, &format!("size{}", i), axis, axis_color(i), o.size[i], fields::SIZE_STEP) {
                        let mut s = o.size;
                        s[i] = v;
                        self.editor.set_transform(2, s);
                        self.editor.fields.clear();
                    }
                }
            }
        }
        // a 3D object turns around its up axis (Y); a 2D one around the axis out of the screen (Z)
        let turn_axis = if self.editor.is_2d { 2 } else { 1 };
        k.section(f, "Turn", None);
        if let Some(v) = self.stepper(f, k, "turn", "Degrees", l.dim, o.rotation[turn_axis], fields::TURN_STEP) {
            let mut r = o.rotation;
            r[turn_axis] = v;
            self.editor.set_transform(1, r);
            self.editor.fields.clear();
        }
        // Physics and Shown in the game
        f.reserve(k.col, space::M);
        let (_, physics) = fields::physics(&o, self.editor.is_2d);
        if !self.editor.is_2d {
            // (2D has Solid and Falls above)
            if let Some(on) = switch_row(f, k, "##physics", "Physics", "Falls, bumps into things and can be pushed", physics) {
                self.editor.set_physics(on);
                self.haptic(0);
            }
        }
        if let Some(on) = switch_row(f, k, "##active", "Shown in the game", "Off: hidden and not running", o.active) {
            self.editor.set_active(on);
            self.haptic(0);
        }
    }

    /// Everything else: Rotation & Size on each axis, every Part, Add Part.
    fn settings_more(&mut self, f: &mut Frame, k: Kit) {
        let l = k.l;
        let Some(o) = self.editor.inspected.clone() else { return };
        k.section(f, "Rotation & Size", None);
        let rows = [("Rotation", o.rotation, 1usize), ("Size", o.size, 2)];
        for (label, v, which) in rows {
            if let Some(n) = self.number_row(f, k, &format!("t{}", which), label, &v, &["X", "Y", "Z"]) {
                self.editor.set_transform(which, [n[0], n[1], n[2]]);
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
                        if let Some(on) = switch_row(f, k, &format!("##b{}", key), &prop.schema.label, "", *b) {
                            self.editor.set_property(&path, if on { "true" } else { "false" });
                        }
                    }
                    (Kind::Choice(options), Value::Text(raw)) => {
                        // a picker list (Sheet::EditorChoice): every value shown, the one it has ticked
                        k.label(f, &prop.schema.label);
                        let (x, y) = f.cursor();
                        // the value is the option's name, or its number when the type has no names for its values
                        let now = fields::choice_now(options, raw);
                        let hit = k.hit(f, &format!("##ch{}", key), x, y, k.col, 46.0);
                        f.fill_rect(x, y, k.col, 46.0, if hit.held { l.fill_pressed } else { l.fill }, radius::MEDIUM);
                        k.strong(f, x + 14.0, y + 13.0, &fields::words(&now), l.text, text::BODY);
                        f.icon(Icon::ChevronRight, x + k.col - 20.0, y + 23.0, 14.0, l.dim);
                        f.reserve(k.col, 46.0 + space::S);
                        if hit.pressed {
                            self.editor.choice =
                                Some(Choice { path: path.clone(), label: prop.schema.label.clone(), options: options.clone(), now });
                            self.open_sheet(Sheet::EditorChoice);
                        }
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
                    (Kind::Int | Kind::Float, Value::Numbers(n)) if n.len() == 1 => {
                        // one number: − and + (a tenth of its range, else one), drag or type
                        let st = number_step(prop.schema.range, prop.schema.kind == Kind::Int);
                        if let Some(v) = self.stepper(f, k, &key, &prop.schema.label, l.dim, n[0], st) {
                            let v = match prop.schema.range {
                                Some((lo, hi)) => v.clamp(lo, hi),
                                None => v,
                            };
                            self.editor.set_property(&path, &fields::numbers_json(&prop.schema.kind, &[v]));
                        }
                    }
                    (kind, Value::Numbers(n)) => {
                        let names: &[&str] = match kind {
                            Kind::Color => &["R", "G", "B", "A"],
                            Kind::Vector(_) => &["X", "Y", "Z", "W"],
                            _ => &[""],
                        };
                        let names = &names[..n.len().min(names.len())];
                        if let Some(v) = self.number_row(f, k, &key, &prop.schema.label, n, names) {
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

    /// One number for a finger: its word at the left, then −, the number, +. The number follows a finger dragged sideways
    /// across it (sent when the finger lifts: one undo step), and a tap on it types a new one (Return or the tick sends it).
    /// The new value when it changed.
    #[allow(clippy::too_many_arguments)]
    fn stepper(&mut self, f: &mut Frame, k: Kit, key: &str, label: &str, tag: Rgba, value: f64, st: Stepper) -> Option<f64> {
        let l = k.l;
        let (x, y) = f.cursor();
        let h = 46.0;
        let lw = 62.0;
        let bw = 46.0;
        let vx = x + lw + bw + 4.0;
        let vw = (k.col - lw - 2.0 * bw - 8.0).max(40.0);
        let mut out = None;
        // the word
        let word = style::fit(label, lw - 6.0, |s| f.measure(s, text::BODY).0);
        k.strong(f, x + 4.0, y + 13.0, &word, tag, text::BODY);
        let typing = self.editor.typing.as_deref() == Some(key);
        // −
        if !typing && step_button(f, k, &format!("##{}-", key), x + lw, y, bw, h, false) {
            out = Some(st.press(value, false));
        }
        if typing {
            // typed: a text box, and a tick in +'s place
            let fkey = format!("s.{}", key);
            if !self.editor.fields.contains_key(&fkey) {
                f.focus_next_input(); // the keyboard comes up at once
            }
            let tb = self.editor.fields.entry(fkey.clone()).or_insert_with(|| TextBox::with(32, &fields::fmt_num(value)));
            f.set_cursor(x + lw, y);
            f.next_width(k.col - lw - bw - 4.0);
            let submitted = f.input_submit(&format!("##{}", fkey), "0", tb, crate::InputKind::Text);
            let t = tb.text();
            let done = k.icon_button(
                f,
                &format!("##{}ok", key),
                x + k.col - bw * 0.5,
                y + h * 0.5,
                44.0,
                Icon::Check,
                l.on_accent,
                Some(l.accent),
                true,
            );
            if submitted || done {
                self.editor.typing = None;
                self.editor.fields.remove(&fkey);
                out = fields::parse_num(&t);
            }
        } else {
            // the number: drag sideways, or tap to type
            let (px, _, down) = f.pointer();
            let hit = k.hit(f, &format!("##{}v", key), vx, y, vw, h);
            let mine = self.editor.scrub.as_ref().is_some_and(|s| s.key == key);
            if hit.held && !mine && self.editor.scrub.is_none() {
                self.editor.scrub = Some(Scrub { key: key.to_string(), x0: px, start: value, value, moved: false });
            }
            let mut shown = value;
            if let Some(s) = self.editor.scrub.as_mut().filter(|s| s.key == key) {
                if down {
                    let dx = px - s.x0;
                    if dx.abs() > SCRUB_SLOP {
                        s.moved = true;
                    }
                    if s.moved {
                        s.value = st.drag(s.start, dx);
                    }
                    shown = s.value;
                } else {
                    let s = self.editor.scrub.take().unwrap_or_default();
                    if s.moved {
                        if (s.value - s.start).abs() > 1e-9 {
                            out = Some(s.value);
                        }
                    } else if hit.pressed {
                        self.editor.typing = Some(key.to_string());
                        self.editor.fields.remove(&format!("s.{}", key));
                    }
                }
            }
            let active = self.editor.scrub.as_ref().is_some_and(|s| s.key == key && s.moved);
            f.fill_rect(vx, y, vw, h, if active { l.tonal } else { l.fill }, radius::MEDIUM);
            if active {
                f.stroke_rect(vx, y, vw, h, l.accent, radius::MEDIUM, 2.0);
            }
            // little marks at the sides: it can be dragged
            for side in [vx + 9.0, vx + vw - 9.0] {
                f.line(side, y + h * 0.5 - 6.0, side, y + h * 0.5 + 6.0, l.faint, 1.5);
            }
            let t = fields::fmt_num(shown);
            let tw = k.width(f, &t, text::HEADLINE - 1.0);
            k.strong(f, vx + (vw - tw) * 0.5, y + 13.0, &t, l.text, text::HEADLINE - 1.0);
            // +
            if step_button(f, k, &format!("##{}+", key), vx + vw + 4.0, y, bw, h, true) {
                out = Some(st.press(value, true));
            }
        }
        f.set_cursor(x, y);
        f.reserve(k.col, h + space::S);
        out.filter(|v| (v - value).abs() > 1e-9)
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
}

/// The step of a Part's single number: a tenth of its range (whole numbers stay whole), else one.
fn number_step(range: Option<(f64, f64)>, int: bool) -> Stepper {
    let step = match range {
        Some((lo, hi)) if hi > lo => {
            let s = (hi - lo) / 10.0;
            if int {
                s.round().max(1.0)
            } else {
                s
            }
        }
        _ => 1.0,
    };
    Stepper { step, per_point: step / 20.0, fine: if int { 1.0 } else { step / 100.0 }, min: range.map(|r| r.0) }
}

/// A − or + button.
#[allow(clippy::too_many_arguments)]
fn step_button(f: &mut Frame, k: Kit, id: &str, x: f32, y: f32, w: f32, h: f32, plus: bool) -> bool {
    let l = k.l;
    let hit = k.hit(f, id, x, y, w, h);
    f.fill_rect(x + 2.0, y + 2.0, w - 4.0, h - 4.0, if hit.held { l.fill_pressed } else { l.fill }, radius::MEDIUM);
    let (cx, cy) = (x + w * 0.5, y + h * 0.5);
    f.line(cx - 8.0, cy, cx + 8.0, cy, l.text, 2.5);
    if plus {
        f.line(cx, cy - 8.0, cx, cy + 8.0, l.text, 2.5);
    }
    hit.pressed
}

/// A row with a switch at the right: the new state when tapped.
fn switch_row(f: &mut Frame, k: Kit, id: &str, title: &str, sub: &str, on: bool) -> Option<bool> {
    let l = k.l;
    let (x, y) = f.cursor();
    let h = if sub.is_empty() { 48.0 } else { 58.0 };
    let hit = k.hit(f, id, x, y, k.col, h);
    if hit.held {
        f.fill_rect(x, y, k.col, h, l.fill_pressed, radius::MEDIUM);
    }
    let tw = k.col - 80.0;
    let t = style::fit(title, tw, |s| f.measure(s, text::HEADLINE - 1.0).0);
    if sub.is_empty() {
        k.strong(f, x + 6.0, y + 14.0, &t, l.text, text::HEADLINE - 1.0);
    } else {
        k.strong(f, x + 6.0, y + 8.0, &t, l.text, text::HEADLINE - 1.0);
        let s = style::fit(sub, tw, |s| f.measure(s, text::CAPTION + 0.5).0);
        f.draw_text(x + 6.0, y + 32.0, &s, l.dim, text::CAPTION + 0.5);
    }
    let (sw, sh) = (52.0, 32.0);
    let (sx, sy) = (x + k.col - sw - 6.0, y + (h - sh) * 0.5);
    f.fill_rect(sx, sy, sw, sh, if on { l.success } else { l.fill_pressed }, radius::PILL);
    let kx = if on { sx + sw - sh * 0.5 } else { sx + sh * 0.5 };
    f.fill_circle(kx, sy + sh * 0.5, sh * 0.5 - 3.0, Rgba::rgb(255, 255, 255));
    f.reserve(k.col, h + space::XS);
    hit.pressed.then_some(!on)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_parts_number_steps_by_a_tenth_of_its_range() {
        let s = number_step(Some((0.0, 8.0)), false);
        assert!((s.step - 0.8).abs() < 1e-9 && s.min == Some(0.0));
        assert_eq!(number_step(Some((0.0, 100.0)), true).step, 10.0);
        assert_eq!(number_step(Some((0.0, 3.0)), true).step, 1.0);
        assert_eq!(number_step(None, false).step, 1.0);
        assert_eq!(number_step(None, false).min, None);
    }
}
