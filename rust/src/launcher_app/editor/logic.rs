//! Logic: an object's Visual Script (the engine's main way to script) made and changed with a finger, inside the touch editor.
//! "Logic" on the Scene view gives the selected object its graph (`vs.attach`: the same .okayvs file and Visual Script part the
//! desktop editor uses) and opens it. The graph is drawn here from what `vs.inspect` with details says of each block (title,
//! colour, badge, plain sentence, problem, setting, plugs and typed values: the Visual Script app's own model calls); every
//! change is one editor command (`vs.add_node`, `vs.connect`, `vs.disconnect`, `vs.set_node`, `vs.duplicate`, `vs.remove_node`,
//! `vs.add_recipe`), so it is one step of the editor's Undo, and Play runs what the file holds.
//!
//! Why drawn here and not with shared/VisualScriptApp: that canvas is the desktop's (mouse hover tips, right-click menus, the
//! wheel, keyboard shortcuts, a Details pane beside it) and reads the mouse itself; a finger needs other rules (big reach
//! around plugs, a magnetic snap, a long press for the menu, pinch zoom) and a phone's sheets. The graph's rules stay in one
//! place, the editor's model: this file only places blocks, draws them and turns touches into those commands.
//!
//! The geometry and the touch rules ([`Graph`], [`Camera`], [`LogicTouch`]) have no drawing and no engine, so they are tested on
//! their own. Written from general node-graph editor behaviour and the platforms' touch conventions (a slop distance, a long
//! press of half a second, targets of at least 44 points); our own code.

use super::layout::R;
use super::EditorView;
use crate::launcher_app::kit::{Row, Variant};
use crate::launcher_app::style::{self, radius, space, text, BUTTON_H};
use crate::launcher_app::App;
use crate::{json_string, Frame, Icon, Rgba, TextBox};
use std::collections::HashMap;

// ---- the graph as it is drawn -------------------------------------------------------------------------------------------------

/// One plug of a block (a value input or output).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Plug {
    pub label: String,
    pub type_name: String,
    pub color: Rgba,
    /// An input with a wire into it.
    pub wired: bool,
    /// The value typed on an unwired input.
    pub value: String,
    /// The block cannot work without it, and it is empty.
    pub needed: bool,
    /// The field it takes: "number", "text", "key", "choice", "object".
    pub kind: String,
    /// A choice field's (label, value) pairs.
    pub choices: Vec<(String, String)>,
}

/// A block's setting (its text field, or a compare sign).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Setting {
    /// "text", "compare" or "key".
    pub kind: String,
    pub shown: String,
    pub hint: String,
    pub editable: bool,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Block {
    pub id: i32,
    pub kind: String,
    pub arg: String,
    pub title: String,
    pub color: Rgba,
    /// "Ready", "Needs input" or "Error".
    pub badge: String,
    /// What it does, or what it needs.
    pub sentence: String,
    /// The graph checker's first problem with it, in words.
    pub problem: Option<String>,
    pub setting: Option<Setting>,
    /// Where it sits, in the graph's own units (the desktop canvas's).
    pub x: f32,
    pub y: f32,
    pub exec_in: bool,
    pub exec_out: Vec<String>,
    pub inputs: Vec<Plug>,
    pub outputs: Vec<Plug>,
}

/// A wire: flow (from a "then" plug into a block) or a value (an output into an input).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Wire {
    pub exec: bool,
    pub from: i32,
    pub pin: usize,
    pub to: i32,
    pub to_pin: usize,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct Graph {
    pub blocks: Vec<Block>,
    pub wires: Vec<Wire>,
    /// The checker's problems that stop something working, as sentences.
    pub problems: Vec<String>,
}

/// A plug on the canvas: its block, which side, flow or value, and its number on that side.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PinRef {
    pub block: i32,
    pub output: bool,
    pub exec: bool,
    pub index: usize,
}

/// A block's width, its header (title and sentence), its setting row, one plug row and the problem band, in graph units.
pub const BLOCK_W: f32 = 230.0;
pub const HEAD_H: f32 = 54.0;
pub const SETTING_H: f32 = 30.0;
pub const ROW: f32 = 30.0;
pub const BAND_H: f32 = 28.0;
/// How far a finger reaches around a plug (screen points, whatever the zoom): a plug is 14 points across, the target 52.
pub const PIN_REACH: f32 = 26.0;
/// A wire being dragged jumps to a plug this close (screen points).
pub const SNAP: f32 = 56.0;
/// A tap this close to a wire takes it.
pub const WIRE_REACH: f32 = 16.0;
pub const MIN_ZOOM: f32 = 0.3;
/// Show all never goes below this (block text stays readable; the rest of a big graph is a slide away).
pub const FIT_MIN_ZOOM: f32 = 0.6;
pub const MAX_ZOOM: f32 = 2.2;

impl Block {
    /// Plug rows: flow in then values on the left, flow outs then values on the right (the desktop canvas's order, VsPinRow).
    pub fn rows(&self) -> usize {
        let left = self.exec_in as usize + self.inputs.len();
        let right = self.exec_out.len() + self.outputs.len();
        left.max(right).max(1)
    }
    fn top_of_rows(&self) -> f32 {
        HEAD_H + if self.setting.is_some() { SETTING_H } else { 0.0 }
    }
    /// Width and height in graph units.
    pub fn size(&self) -> (f32, f32) {
        let band = if self.problem.is_some() { BAND_H } else { 0.0 };
        (BLOCK_W, self.top_of_rows() + self.rows() as f32 * ROW + band + 6.0)
    }
    /// The row a plug is on.
    pub fn pin_row(&self, p: PinRef) -> usize {
        match (p.output, p.exec) {
            (false, true) => 0,
            (false, false) => self.exec_in as usize + p.index,
            (true, true) => p.index,
            (true, false) => self.exec_out.len() + p.index,
        }
    }
    /// A plug's centre in graph units.
    pub fn pin_pos(&self, p: PinRef) -> (f32, f32) {
        let x = if p.output { self.x + BLOCK_W } else { self.x };
        (x, self.y + self.top_of_rows() + self.pin_row(p) as f32 * ROW + ROW * 0.5)
    }
    /// Every plug it has.
    pub fn pins(&self) -> Vec<PinRef> {
        let mut v = Vec::new();
        let b = self.id;
        if self.exec_in {
            v.push(PinRef { block: b, output: false, exec: true, index: 0 });
        }
        v.extend((0..self.inputs.len()).map(|i| PinRef { block: b, output: false, exec: false, index: i }));
        v.extend((0..self.exec_out.len()).map(|i| PinRef { block: b, output: true, exec: true, index: i }));
        v.extend((0..self.outputs.len()).map(|i| PinRef { block: b, output: true, exec: false, index: i }));
        v
    }
}

impl Graph {
    pub fn block(&self, id: i32) -> Option<&Block> {
        self.blocks.iter().find(|b| b.id == id)
    }
    /// The two plugs a wire joins.
    pub fn wire_pins(w: &Wire) -> (PinRef, PinRef) {
        (
            PinRef { block: w.from, output: true, exec: w.exec, index: w.pin },
            PinRef { block: w.to, output: false, exec: w.exec, index: if w.exec { 0 } else { w.to_pin } },
        )
    }
    /// The box around every block (graph units), or None for an empty graph.
    pub fn bounds(&self) -> Option<(f32, f32, f32, f32)> {
        let mut it = self.blocks.iter();
        let first = it.next()?;
        let (w, h) = first.size();
        let mut r = (first.x, first.y, first.x + w, first.y + h);
        for b in it {
            let (w, h) = b.size();
            r = (r.0.min(b.x), r.1.min(b.y), r.2.max(b.x + w), r.3.max(b.y + h));
        }
        Some(r)
    }
}

/// Where a recipe's blocks go: under every block as drawn, lined up with the leftmost (None for an empty graph: the model's
/// own corner).
pub fn free_corner(g: &Graph) -> Option<(f32, f32)> {
    let (x0, _, _, y1) = g.bounds()?;
    Some((x0, y1 + 40.0))
}

/// Where a new block goes beside block `anchor`: to its right at the same height, lower down until it covers no block as
/// drawn (a block `rows` plug rows tall; the model's own placing uses smaller estimated sizes), then one column further.
pub fn place_beside(g: &Graph, anchor: i32, rows: usize) -> Option<(f32, f32)> {
    let a = g.block(anchor)?;
    let h = HEAD_H + rows.max(1) as f32 * ROW + 6.0;
    let gap = 26.0;
    let free = |x: f32, y: f32| {
        g.blocks.iter().all(|b| {
            let (bw, bh) = b.size();
            x + BLOCK_W + gap <= b.x || b.x + bw + gap <= x || y + h + gap <= b.y || b.y + bh + gap <= y
        })
    };
    for col in 0..6 {
        let x = a.x + (BLOCK_W + 70.0) * (col + 1) as f32;
        let mut y = a.y;
        for _ in 0..40 {
            if free(x, y) {
                return Some((x, y));
            }
            y += 20.0;
        }
    }
    Some((a.x + BLOCK_W + 70.0, a.y))
}

/// Where the graph is on the screen: the canvas's top-left corner, the pan and the zoom (points per graph unit).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Camera {
    pub ox: f32,
    pub oy: f32,
    pub pan_x: f32,
    pub pan_y: f32,
    pub zoom: f32,
}

impl Default for Camera {
    fn default() -> Camera {
        Camera { ox: 0.0, oy: 0.0, pan_x: 20.0, pan_y: 20.0, zoom: 0.9 }
    }
}

impl Camera {
    pub fn to_screen(&self, x: f32, y: f32) -> (f32, f32) {
        (self.ox + self.pan_x + x * self.zoom, self.oy + self.pan_y + y * self.zoom)
    }
    pub fn to_world(&self, x: f32, y: f32) -> (f32, f32) {
        ((x - self.ox - self.pan_x) / self.zoom, (y - self.oy - self.pan_y) / self.zoom)
    }
    /// Zoom by `factor` about the screen point (cx, cy): the graph under it stays under it.
    pub fn zoom_about(&mut self, factor: f32, cx: f32, cy: f32) {
        let (wx, wy) = self.to_world(cx, cy);
        self.zoom = (self.zoom * factor).clamp(MIN_ZOOM, MAX_ZOOM);
        self.pan_x = cx - self.ox - wx * self.zoom;
        self.pan_y = cy - self.oy - wy * self.zoom;
    }
    /// Show every block in a canvas `w` x `h` points (readable: not above 1.1, not below [`FIT_MIN_ZOOM`]).
    pub fn fit(&mut self, g: &Graph, w: f32, h: f32) {
        let Some((x0, y0, x1, y1)) = g.bounds() else {
            *self = Camera { ox: self.ox, oy: self.oy, ..Default::default() };
            return;
        };
        let m = 24.0;
        self.zoom = ((w - 2.0 * m) / (x1 - x0).max(1.0)).min((h - 2.0 * m) / (y1 - y0).max(1.0)).clamp(FIT_MIN_ZOOM, 1.1);
        self.pan_x = (w - (x1 - x0) * self.zoom) * 0.5 - x0 * self.zoom;
        self.pan_y = m.min((h - (y1 - y0) * self.zoom) * 0.5) - y0 * self.zoom;
    }
}

fn dist2(a: (f32, f32), b: (f32, f32)) -> f32 {
    (a.0 - b.0) * (a.0 - b.0) + (a.1 - b.1) * (a.1 - b.1)
}

/// A plug's centre on the screen.
pub fn pin_screen(g: &Graph, cam: &Camera, p: PinRef) -> Option<(f32, f32)> {
    let b = g.block(p.block)?;
    let (x, y) = b.pin_pos(p);
    Some(cam.to_screen(x, y))
}

/// The plug under a finger at (x, y): the nearest within [`PIN_REACH`] points.
pub fn pin_at(g: &Graph, cam: &Camera, x: f32, y: f32) -> Option<PinRef> {
    let mut best = None;
    let mut best_d = PIN_REACH * PIN_REACH;
    for b in &g.blocks {
        for p in b.pins() {
            let (wx, wy) = b.pin_pos(p);
            let d = dist2(cam.to_screen(wx, wy), (x, y));
            if d < best_d {
                best_d = d;
                best = Some(p);
            }
        }
    }
    best
}

/// The block under (x, y): the one drawn last (on top) wins.
pub fn block_at(g: &Graph, cam: &Camera, x: f32, y: f32) -> Option<i32> {
    for b in g.blocks.iter().rev() {
        let (w, h) = b.size();
        let (sx, sy) = cam.to_screen(b.x, b.y);
        if x >= sx && x < sx + w * cam.zoom && y >= sy && y < sy + h * cam.zoom {
            return Some(b.id);
        }
    }
    None
}

/// Plugs a wire from `from` could go to: the other side, the same kind (flow to flow, value to value), another block.
pub fn fits(from: PinRef, to: PinRef) -> bool {
    from.block != to.block && from.output != to.output && from.exec == to.exec
}

/// The plug a wire dragged from `from` and let go at (x, y) joins: the nearest that fits within [`SNAP`] points (the magnet).
pub fn snap_target(g: &Graph, cam: &Camera, from: PinRef, x: f32, y: f32) -> Option<PinRef> {
    let mut best = None;
    let mut best_d = SNAP * SNAP;
    for b in &g.blocks {
        for p in b.pins() {
            if !fits(from, p) {
                continue;
            }
            let (wx, wy) = b.pin_pos(p);
            let d = dist2(cam.to_screen(wx, wy), (x, y));
            if d < best_d {
                best_d = d;
                best = Some(p);
            }
        }
    }
    best
}

/// The curve a wire is drawn as between two screen points (the desktop canvas's: a cubic whose handles reach out sideways
/// half the gap, at least 50 points times the zoom), as `n` + 1 points.
pub fn curve(a: (f32, f32), b: (f32, f32), zoom: f32, n: usize) -> Vec<(f32, f32)> {
    let dx = (50.0 * zoom).max((b.0 - a.0).abs() * 0.5);
    let (c1, c2) = ((a.0 + dx, a.1), (b.0 - dx, b.1));
    (0..=n)
        .map(|i| {
            let t = i as f32 / n.max(1) as f32;
            let u = 1.0 - t;
            let (k0, k1, k2, k3) = (u * u * u, 3.0 * u * u * t, 3.0 * u * t * t, t * t * t);
            (k0 * a.0 + k1 * c1.0 + k2 * c2.0 + k3 * b.0, k0 * a.1 + k1 * c1.1 + k2 * c2.1 + k3 * b.1)
        })
        .collect()
}

/// The distance from (px, py) to the segment a-b.
pub fn seg_distance(px: f32, py: f32, a: (f32, f32), b: (f32, f32)) -> f32 {
    let (dx, dy) = (b.0 - a.0, b.1 - a.1);
    let len2 = dx * dx + dy * dy;
    let t = if len2 > 1e-9 { (((px - a.0) * dx + (py - a.1) * dy) / len2).clamp(0.0, 1.0) } else { 0.0 };
    dist2((a.0 + dx * t, a.1 + dy * t), (px, py)).sqrt()
}

/// The wire under a tap at (x, y): the nearest within [`WIRE_REACH`] points (its index in `g.wires`).
pub fn wire_at(g: &Graph, cam: &Camera, x: f32, y: f32) -> Option<usize> {
    let mut best = None;
    let mut best_d = WIRE_REACH;
    for (i, w) in g.wires.iter().enumerate() {
        let (a, b) = Graph::wire_pins(w);
        let (Some(pa), Some(pb)) = (pin_screen(g, cam, a), pin_screen(g, cam, b)) else { continue };
        let pts = curve(pa, pb, cam.zoom, 24);
        for s in pts.windows(2) {
            let d = seg_distance(x, y, s[0], s[1]);
            if d < best_d {
                best_d = d;
                best = Some(i);
            }
        }
    }
    best
}

// ---- the fingers on the canvas ------------------------------------------------------------------------------------------------

/// What the canvas saw this frame (screen points).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct TouchIn {
    pub x: f32,
    pub y: f32,
    pub down: bool,
    /// The finger is on the canvas itself (not on a button or a sheet over it).
    pub inside: bool,
    pub now: f64,
    pub pinch: bool,
    pub pinch_delta: f32,
    pub center: (f32, f32),
    pub wheel: f32,
}

/// What to do.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Act {
    /// Slide the canvas (points).
    Pan(f32, f32),
    /// Zoom by a factor about a screen point.
    Zoom(f32, f32, f32),
    Select(i32),
    /// A tap on empty space: nothing selected.
    Clear,
    /// A block follows the finger (points moved since the last frame).
    Move(i32, f32, f32),
    /// The finger let go of a moved block (its new place is kept: one undo step).
    Drop(i32),
    /// A long press on a block: its menu.
    Menu(i32),
    /// A tap on a wire: it goes.
    TapWire(usize),
    /// A wire is dragged out of a plug; its end follows the finger.
    WireStart(PinRef),
    WireMove(f32, f32),
    /// Let go on (or near) a plug that fits: the two are wired.
    Connect(PinRef, PinRef),
    /// Let go anywhere else.
    WireCancel,
}

/// How far a press may move and still be a tap (points); how long a still press takes to open the menu (seconds).
pub const SLOP: f32 = 10.0;
pub const LONG_PRESS: f64 = 0.5;

#[derive(Clone, Copy, Debug, Default, PartialEq)]
enum St {
    #[default]
    Idle,
    OnBlock {
        id: i32,
        sx: f32,
        sy: f32,
        t0: f64,
    },
    OnEmpty {
        sx: f32,
        sy: f32,
    },
    Panning {
        lx: f32,
        ly: f32,
    },
    Moving {
        id: i32,
        lx: f32,
        ly: f32,
    },
    Wiring {
        from: PinRef,
    },
    Pinching {
        cx: f32,
        cy: f32,
    },
    /// Until the finger lifts (after a pinch or a long press).
    Waiting,
}

#[derive(Clone, Debug, Default)]
pub struct LogicTouch {
    st: St,
    was_down: bool,
}

impl LogicTouch {
    /// A finger is busy on the canvas (the next press starts nothing new).
    pub fn busy(&self) -> bool {
        self.st != St::Idle
    }
    /// A wire is being dragged.
    pub fn wiring(&self) -> Option<PinRef> {
        match self.st {
            St::Wiring { from } => Some(from),
            _ => None,
        }
    }

    /// One frame of the canvas's touch rules.
    pub fn step(&mut self, i: &TouchIn, g: &Graph, cam: &Camera) -> Vec<Act> {
        let mut out = Vec::new();
        if i.inside && i.wheel != 0.0 {
            out.push(Act::Zoom(1.15f32.powf(i.wheel), i.x, i.y));
        }
        let pressed = i.down && !self.was_down;
        self.was_down = i.down;
        if i.pinch {
            match self.st {
                St::Moving { id, .. } => out.push(Act::Drop(id)),
                St::Wiring { .. } => out.push(Act::WireCancel),
                St::Pinching { cx, cy } if i.center != (cx, cy) => out.push(Act::Pan(i.center.0 - cx, i.center.1 - cy)),
                _ => {}
            }
            if self.st == St::Idle && !i.inside {
                return out;
            }
            if i.pinch_delta > 0.0 && (i.pinch_delta - 1.0).abs() > 1e-4 {
                out.push(Act::Zoom(i.pinch_delta, i.center.0, i.center.1));
            }
            self.st = St::Pinching { cx: i.center.0, cy: i.center.1 };
            return out;
        }
        let moved = |sx: f32, sy: f32| (i.x - sx).abs() > SLOP || (i.y - sy).abs() > SLOP;
        match self.st {
            St::Idle => {
                if pressed && i.inside {
                    if let Some(p) = pin_at(g, cam, i.x, i.y) {
                        self.st = St::Wiring { from: p };
                        out.push(Act::WireStart(p));
                        out.push(Act::WireMove(i.x, i.y));
                    } else if let Some(id) = block_at(g, cam, i.x, i.y) {
                        self.st = St::OnBlock { id, sx: i.x, sy: i.y, t0: i.now };
                    } else {
                        self.st = St::OnEmpty { sx: i.x, sy: i.y };
                    }
                }
            }
            St::OnBlock { id, sx, sy, t0 } => {
                if !i.down {
                    out.push(Act::Select(id));
                    self.st = St::Idle;
                } else if moved(sx, sy) {
                    out.push(Act::Select(id));
                    out.push(Act::Move(id, i.x - sx, i.y - sy));
                    self.st = St::Moving { id, lx: i.x, ly: i.y };
                } else if i.now - t0 >= LONG_PRESS {
                    out.push(Act::Select(id));
                    out.push(Act::Menu(id));
                    self.st = St::Waiting;
                }
            }
            St::OnEmpty { sx, sy } => {
                if !i.down {
                    out.push(match wire_at(g, cam, sx, sy) {
                        Some(w) => Act::TapWire(w),
                        None => Act::Clear,
                    });
                    self.st = St::Idle;
                } else if moved(sx, sy) {
                    out.push(Act::Pan(i.x - sx, i.y - sy));
                    self.st = St::Panning { lx: i.x, ly: i.y };
                }
            }
            St::Panning { lx, ly } => {
                if !i.down {
                    self.st = St::Idle;
                } else if (i.x, i.y) != (lx, ly) {
                    out.push(Act::Pan(i.x - lx, i.y - ly));
                    self.st = St::Panning { lx: i.x, ly: i.y };
                }
            }
            St::Moving { id, lx, ly } => {
                if !i.down {
                    out.push(Act::Drop(id));
                    self.st = St::Idle;
                } else if (i.x, i.y) != (lx, ly) {
                    out.push(Act::Move(id, i.x - lx, i.y - ly));
                    self.st = St::Moving { id, lx: i.x, ly: i.y };
                }
            }
            St::Wiring { from } => {
                if !i.down {
                    out.push(match snap_target(g, cam, from, i.x, i.y) {
                        Some(to) => Act::Connect(from, to),
                        None => Act::WireCancel,
                    });
                    self.st = St::Idle;
                } else {
                    out.push(Act::WireMove(i.x, i.y));
                }
            }
            St::Pinching { .. } | St::Waiting => {
                if !i.down {
                    self.st = St::Idle;
                } else {
                    self.st = St::Waiting;
                }
            }
        }
        out
    }
}

// ---- reading the graph ------------------------------------------------------------------------------------------------------

/// "Label~value|Label~value" as pairs (a bare item is both).
pub fn parse_choices(s: &str) -> Vec<(String, String)> {
    s.split('|')
        .filter(|c| !c.is_empty())
        .map(|c| match c.split_once('~') {
            Some((l, v)) => (l.to_string(), v.to_string()),
            None => (c.to_string(), c.to_string()),
        })
        .collect()
}

/// The next choice after `now` (by value, or by label), going round.
pub fn next_choice(choices: &[(String, String)], now: &str) -> Option<String> {
    if choices.is_empty() {
        return None;
    }
    let at = choices.iter().position(|(l, v)| v == now || l == now);
    Some(choices[at.map(|i| (i + 1) % choices.len()).unwrap_or(0)].1.clone())
}

/// The compare signs a Compare block takes.
pub const COMPARE_SIGNS: [&str; 6] = [">", "<", ">=", "<=", "==", "!="];

fn read_plug(a: &crate::Answer, at: &str) -> Plug {
    let t = |k: &str| a.text(&format!("{}.{}", at, k)).unwrap_or_default();
    let n = |k: &str| a.number(&format!("{}.{}", at, k)).unwrap_or(0.0);
    Plug {
        label: t("label"),
        type_name: t("type"),
        color: Rgba(n("color") as u32),
        wired: n("wired") == 1.0,
        value: t("value"),
        needed: n("needed") == 1.0,
        kind: t("kind"),
        choices: parse_choices(&t("choices")),
    }
}

/// The graph out of `vs.inspect` with details.
pub fn read_graph(a: &crate::Answer) -> Graph {
    let mut g = Graph::default();
    for i in 0.. {
        let at = format!("data.nodes.{}", i);
        let Some(id) = a.number(&format!("{}.id", at)) else { break };
        let t = |k: &str| a.text(&format!("{}.{}", at, k)).unwrap_or_default();
        let n = |k: &str| a.number(&format!("{}.{}", at, k));
        let mut b = Block {
            id: id as i32,
            kind: t("type"),
            arg: t("arg"),
            title: t("title"),
            color: Rgba(n("color").unwrap_or(0.0) as u32),
            badge: t("badge"),
            sentence: t("sentence"),
            problem: a.text(&format!("{}.problem", at)),
            x: n("x").unwrap_or(0.0) as f32,
            y: n("y").unwrap_or(0.0) as f32,
            exec_in: n("execIn") == Some(1.0),
            ..Default::default()
        };
        if b.title.is_empty() {
            b.title = b.kind.clone();
        }
        if a.text(&format!("{}.setting", at)).is_some() {
            b.setting = Some(Setting {
                kind: t("setting.kind"),
                shown: t("setting.shown"),
                hint: t("setting.hint"),
                editable: n("setting.editable") == Some(1.0),
            });
        }
        for j in 0.. {
            let Some(l) = a.text(&format!("{}.execOut.{}", at, j)) else { break };
            b.exec_out.push(l);
        }
        for j in 0.. {
            let p = format!("{}.inputs.{}", at, j);
            if a.text(&format!("{}.label", p)).is_none() {
                break;
            }
            b.inputs.push(read_plug(a, &p));
        }
        for j in 0.. {
            let p = format!("{}.outputs.{}", at, j);
            if a.text(&format!("{}.label", p)).is_none() {
                break;
            }
            b.outputs.push(read_plug(a, &p));
        }
        g.blocks.push(b);
    }
    let num = |p: String| a.number(&p).unwrap_or(-1.0);
    for i in 0.. {
        let at = format!("data.exec.{}", i);
        if a.number(&format!("{}.from", at)).is_none() {
            break;
        }
        g.wires.push(Wire {
            exec: true,
            from: num(format!("{}.from", at)) as i32,
            pin: num(format!("{}.pin", at)).max(0.0) as usize,
            to: num(format!("{}.to", at)) as i32,
            to_pin: 0,
        });
    }
    for i in 0.. {
        let at = format!("data.data.{}", i);
        if a.number(&format!("{}.from", at)).is_none() {
            break;
        }
        g.wires.push(Wire {
            exec: false,
            from: num(format!("{}.from", at)) as i32,
            pin: num(format!("{}.pin", at)).max(0.0) as usize,
            to: num(format!("{}.to", at)) as i32,
            to_pin: num(format!("{}.toPin", at)).max(0.0) as usize,
        });
    }
    for i in 0.. {
        let at = format!("data.issues.{}", i);
        let Some(m) = a.text(&format!("{}.message", at)) else { break };
        if a.text(&format!("{}.severity", at)).as_deref() == Some("error") {
            g.problems.push(m);
        }
    }
    g
}

// ---- the logic editor's state -------------------------------------------------------------------------------------------------

/// A sheet over the canvas.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum LogicSheet {
    #[default]
    None,
    /// The Add Block list.
    Blocks,
    Recipes,
    /// A block's menu (a long press).
    Menu(i32),
}

/// A row of the Add Block list.
#[derive(Clone, Debug, PartialEq)]
pub struct BlockRow {
    pub kind: String,
    pub title: String,
    pub help: String,
}

/// A recipe: a small ready graph for a whole job.
#[derive(Clone, Debug, PartialEq)]
pub struct Recipe {
    pub name: String,
    pub blurb: String,
    pub needs: String,
}

#[derive(Default)]
pub struct Logic {
    /// The object it belongs to (id and name) and its graph file.
    pub object: String,
    pub object_name: String,
    pub path: String,
    pub graph: Graph,
    pub cam: Camera,
    /// The canvas's size on the screen (points), as last drawn.
    pub view: (f32, f32),
    /// The view is fitted to the blocks on the next frame (a new graph, a recipe added).
    pub refit: bool,
    pub selected: Option<i32>,
    pub touch: LogicTouch,
    /// A block being moved: how far it has moved so far (graph units), drawn before it is kept.
    pub moving: Option<(i32, f32, f32)>,
    /// A wire being dragged: its plug, and where the finger is.
    pub wire: Option<(PinRef, f32, f32)>,
    pub sheet: LogicSheet,
    pub search: Option<TextBox>,
    pub topic: Option<String>,
    pub topics: Vec<(String, String, usize)>,
    pub rows: Vec<BlockRow>,
    rows_for: Option<(String, Option<String>)>,
    pub recipes: Vec<Recipe>,
    /// What is typed in a block's fields (by field key) until it is sent.
    pub fields: HashMap<String, TextBox>,
}

impl EditorView {
    /// Open the selected object's logic: its graph (made and attached when it has none), drawn and ready to change.
    pub fn logic_open(&mut self) -> bool {
        let Some(id) = self.selected.clone() else {
            self.message = "Tap an object first, then Logic.".into();
            return false;
        };
        let name = self.rows.iter().find(|r| r.id == id).map(|r| r.name.clone()).unwrap_or_default();
        let a = match self.run("vs.attach", &format!("{{\"object\":{}}}", json_string(&id))) {
            Ok(a) => a,
            Err(e) => {
                self.message = format!("Could not open its logic: {}", e.message);
                return false;
            }
        };
        let path = a.text("data.graph").unwrap_or_default();
        if a.number("data.created") == Some(1.0) {
            self.message = format!("{} has logic now. Add a block or start from a recipe.", name);
        }
        self.logic = Some(Logic { object: id, object_name: name, path, refit: true, ..Default::default() });
        let _ = self.reload();
        self.logic_reload();
        true
    }

    /// Where the logic's object is now (while playing: in the running game).
    pub fn logic_object_position(&mut self) -> Option<[f32; 3]> {
        let id = self.logic.as_ref()?.object.clone();
        self.run("transform.get", &format!("{{\"object\":{}}}", json_string(&id))).ok()?.vec3("data.position")
    }

    /// Back to the scene.
    pub fn logic_close(&mut self) {
        self.logic = None;
    }

    /// Read the graph again (after any change, an undo, a redo).
    pub fn logic_reload(&mut self) {
        let Some(path) = self.logic.as_ref().map(|l| l.path.clone()) else { return };
        let r = self.run("vs.inspect", &format!("{{\"graph\":{},\"details\":true}}", json_string(&path)));
        let Some(l) = self.logic.as_mut() else { return };
        match r {
            Ok(a) => {
                l.graph = read_graph(&a);
                if l.selected.is_some_and(|s| l.graph.block(s).is_none()) {
                    l.selected = None;
                }
                l.fields.clear();
            }
            Err(e) => self.message = e.message,
        }
    }

    /// One change to the graph: `rest` is the command's arguments after the graph. The answer when it worked; the message says
    /// what was done or why not.
    fn logic_edit(&mut self, command: &str, rest: &str, done: &str) -> Option<crate::Answer> {
        let path = self.logic.as_ref()?.path.clone();
        let args = if rest.is_empty() {
            format!("{{\"graph\":{}}}", json_string(&path))
        } else {
            format!("{{\"graph\":{},{}}}", json_string(&path), rest)
        };
        let r = self.run(command, &args);
        let out = match r {
            Ok(a) => {
                self.message = done.to_string();
                Some(a)
            }
            Err(e) => {
                self.message = e.message;
                None
            }
        };
        let _ = self.reload(); // Undo and Redo, unsaved
        self.logic_reload();
        out
    }

    /// Where a new block goes: the middle of the canvas as shown.
    fn logic_spot(&self) -> (f32, f32) {
        let Some(l) = self.logic.as_ref() else { return (40.0, 40.0) };
        let (w, h) = l.view;
        let (x, y) = l.cam.to_world(l.cam.ox + w * 0.5, l.cam.oy + h * 0.35);
        (x - BLOCK_W * 0.5, y)
    }

    /// Add a block from the list: joined to the selected block when a plug fits (placed beside it), else in the middle.
    pub fn logic_add_block(&mut self, kind: &str, title: &str) -> bool {
        let after = self.logic.as_ref().and_then(|l| l.selected);
        let spot = after.and_then(|a| self.logic.as_ref().and_then(|l| place_beside(&l.graph, a, 3)));
        let rest = match (after, spot) {
            (Some(a), Some((x, y))) => format!("\"type\":{},\"after\":{},\"x\":{},\"y\":{}", json_string(kind), a, x.round(), y.round()),
            (Some(a), None) => format!("\"type\":{},\"after\":{}", json_string(kind), a),
            (None, _) => {
                let (x, y) = self.logic_spot();
                format!("\"type\":{},\"x\":{},\"y\":{}", json_string(kind), x.round(), y.round())
            }
        };
        let Some(a) = self.logic_edit("vs.add_node", &rest, &format!("Added {}.", title)) else { return false };
        if a.number("data.wired") == Some(1.0) {
            self.message = format!("Added {} and joined it to the block before.", title);
        }
        if let (Some(id), Some(l)) = (a.number("data.node"), self.logic.as_mut()) {
            l.selected = Some(id as i32);
        }
        true
    }

    /// Put recipe `index` (of [`Logic::recipes`], which is in the phone's order) on the graph, by its name; the object gets the
    /// parts it needs.
    pub fn logic_add_recipe(&mut self, index: usize) -> bool {
        let Some(l) = self.logic.as_ref() else { return false };
        let name = l.recipes.get(index).map(|r| r.name.clone()).unwrap_or_else(|| index.to_string());
        let mut rest = format!("\"recipe\":{},\"object\":{}", json_string(&name), json_string(&l.object));
        if let Some((x, y)) = free_corner(&l.graph) {
            rest += &format!(",\"x\":{},\"y\":{}", x.round(), y.round());
        }
        let ok = self.logic_edit("vs.add_recipe", &rest, &format!("Added the recipe {}. Press Play to try it.", name)).is_some();
        if let Some(l) = self.logic.as_mut() {
            l.refit = ok;
            l.selected = None;
        }
        ok
    }

    /// Wire two plugs (either way round). The model's rules refuse what does not fit, in plain words.
    pub fn logic_connect(&mut self, a: PinRef, b: PinRef) -> bool {
        let (out, inp) = if a.output { (a, b) } else { (b, a) };
        let rest = if out.exec {
            format!("\"kind\":\"exec\",\"from\":{},\"pin\":{},\"to\":{}", out.block, out.index, inp.block)
        } else {
            format!("\"kind\":\"data\",\"from\":{},\"pin\":{},\"to\":{},\"toPin\":{}", out.block, out.index, inp.block, inp.index)
        };
        self.logic_edit("vs.connect", &rest, "Connected.").is_some()
    }

    /// Take a wire away (a tap on it).
    pub fn logic_cut_wire(&mut self, w: Wire) -> bool {
        let rest = if w.exec {
            format!("\"kind\":\"exec\",\"from\":{},\"pin\":{},\"to\":{}", w.from, w.pin, w.to)
        } else {
            format!("\"kind\":\"data\",\"to\":{},\"toPin\":{}", w.to, w.to_pin)
        };
        self.logic_edit("vs.disconnect", &rest, "Wire removed. Undo brings it back.").is_some()
    }

    pub fn logic_duplicate(&mut self, id: i32) -> bool {
        let a = self.logic_edit("vs.duplicate", &format!("\"node\":{}", id), "Copied.");
        if let (Some(n), Some(l)) = (a.as_ref().and_then(|a| a.number("data.node")), self.logic.as_mut()) {
            l.selected = Some(n as i32);
        }
        a.is_some()
    }
    pub fn logic_delete(&mut self, id: i32) -> bool {
        self.logic_edit("vs.remove_node", &format!("\"node\":{}", id), "Deleted the block.").is_some()
    }
    /// Every wire of a block goes.
    pub fn logic_disconnect(&mut self, id: i32) -> bool {
        self.logic_edit("vs.disconnect", &format!("\"kind\":\"all\",\"node\":{}", id), "Took its wires away.").is_some()
    }
    /// A moved block is kept where it was let go.
    pub fn logic_place(&mut self, id: i32, x: f32, y: f32) -> bool {
        self.logic_edit("vs.set_node", &format!("\"node\":{},\"x\":{},\"y\":{}", id, x.round(), y.round()), "").is_some()
    }
    /// A typed value on an unwired input.
    pub fn logic_set_value(&mut self, id: i32, input: usize, value: &str) -> bool {
        self.logic_edit("vs.set_node", &format!("\"node\":{},\"input\":{},\"value\":{}", id, input, json_string(value)), "").is_some()
    }
    /// A block's setting.
    pub fn logic_set_setting(&mut self, id: i32, value: &str) -> bool {
        self.logic_edit("vs.set_node", &format!("\"node\":{},\"arg\":{}", id, json_string(value)), "").is_some()
    }
    pub fn logic_undo(&mut self) -> bool {
        let ok = self.undo();
        self.logic_reload();
        ok
    }
    pub fn logic_redo(&mut self) -> bool {
        let ok = self.redo();
        self.logic_reload();
        ok
    }

    /// The Add Block list for what is typed and the topic chosen (read again only when they change).
    pub fn logic_palette(&mut self) {
        let Some(l) = self.logic.as_ref() else { return };
        let query = l.search.as_ref().map(|t| t.text()).unwrap_or_default();
        let want = (query.trim().to_string(), l.topic.clone());
        if l.rows_for.as_ref() == Some(&want) {
            return;
        }
        let mut args = format!("{{\"max\":120,\"query\":{}", json_string(&want.0));
        if let Some(t) = &want.1 {
            args += &format!(",\"topic\":{}", json_string(t));
        }
        args.push('}');
        let r = self.run("vs.palette", &args);
        let Some(l) = self.logic.as_mut() else { return };
        l.rows_for = Some(want);
        let Ok(a) = r else { return };
        l.rows.clear();
        for i in 0.. {
            let at = format!("data.blocks.{}", i);
            let Some(kind) = a.text(&format!("{}.type", at)) else { break };
            l.rows.push(BlockRow {
                title: a.text(&format!("{}.title", at)).unwrap_or_else(|| kind.clone()),
                help: a.text(&format!("{}.help", at)).unwrap_or_default(),
                kind,
            });
        }
        if l.topics.is_empty() {
            for i in 0.. {
                let at = format!("data.topics.{}", i);
                let Some(name) = a.text(&format!("{}.name", at)) else { break };
                let blurb = a.text(&format!("{}.blurb", at)).unwrap_or_default();
                let n = a.number(&format!("{}.count", at)).unwrap_or(0.0) as usize;
                l.topics.push((name, blurb, n));
            }
        }
    }

    /// The recipes (read once).
    pub fn logic_recipes(&mut self) {
        if self.logic.as_ref().is_none_or(|l| !l.recipes.is_empty()) {
            return;
        }
        let Ok(a) = self.run("vs.recipes", "{}") else { return };
        let mut v = Vec::new();
        for i in 0.. {
            let at = format!("data.recipes.{}", i);
            let Some(name) = a.text(&format!("{}.name", at)) else { break };
            v.push(Recipe {
                name,
                blurb: a.text(&format!("{}.blurb", at)).unwrap_or_default(),
                needs: a.text(&format!("{}.needs", at)).unwrap_or_default(),
            });
        }
        // the four a phone game starts with most often come first
        const FIRST: [&str; 4] = ["Move with arrow keys", "Jump with Space", "Collect coins and score", "Restart when falling"];
        v.sort_by_key(|r| FIRST.iter().position(|n| *n == r.name).unwrap_or(FIRST.len()));
        if let Some(l) = self.logic.as_mut() {
            l.recipes = v;
        }
    }

    /// The steps OKAY_APP_EDITOR runs for screenshots and tries ([`EditorView::try_steps`]): `logic` (the selected object's),
    /// `recipe:NAME`, `add:TYPE`, `block:N` (select the Nth block), `setting:TEXT` (the selected block's), `palette` or `palette:WORDS`, `recipes`, `menu`, `wire`
    /// (wire the first two blocks that fit). False for a step that is not one of these.
    pub fn logic_try_step(&mut self, what: &str, arg: &str) -> bool {
        match what {
            "logic" => {
                self.logic_open();
            }
            "recipe" => {
                self.logic_recipes();
                let i = self.logic.as_ref().and_then(|l| l.recipes.iter().position(|r| r.name.eq_ignore_ascii_case(arg)));
                match i {
                    Some(i) => {
                        self.logic_add_recipe(i);
                    }
                    None => self.message = format!("OKAY_APP_EDITOR: no recipe called {}", arg),
                }
            }
            "add" => {
                self.logic_add_block(arg, arg);
            }
            "block" => {
                if let Some(l) = self.logic.as_mut() {
                    l.selected = arg.parse::<usize>().ok().and_then(|i| l.graph.blocks.get(i)).map(|b| b.id);
                }
            }
            "palette" => {
                if let Some(l) = self.logic.as_mut() {
                    l.sheet = LogicSheet::Blocks;
                    l.search = Some(TextBox::with(64, arg));
                }
            }
            "recipes" => {
                self.logic_recipes();
                if let Some(l) = self.logic.as_mut() {
                    l.sheet = LogicSheet::Recipes;
                }
            }
            "setting" => {
                if let Some(id) = self.logic.as_ref().and_then(|l| l.selected) {
                    self.logic_set_setting(id, arg);
                }
            }
            "menu" => {
                if let Some(l) = self.logic.as_mut() {
                    if let Some(s) = l.selected {
                        l.sheet = LogicSheet::Menu(s);
                    }
                }
            }
            "wire" => {
                let pair = self.logic.as_ref().and_then(|l| {
                    let g = &l.graph;
                    for a in &g.blocks {
                        for b in &g.blocks {
                            for p in a.pins().into_iter().filter(|p| p.output) {
                                if let Some(q) = b.pins().into_iter().find(|q| fits(p, *q)) {
                                    let taken = g.wires.iter().any(|w| Graph::wire_pins(w).1 == q);
                                    if !taken {
                                        return Some((p, q));
                                    }
                                }
                            }
                        }
                    }
                    None
                });
                if let Some((p, q)) = pair {
                    self.logic_connect(p, q);
                }
            }
            _ => return false,
        }
        true
    }
}

// ---- drawing ------------------------------------------------------------------------------------------------------------------

/// Where "Logic" sits on the Scene view (left of Focus, along the bottom).
pub fn logic_button_rect(view: R) -> R {
    R::new(view.x + view.w - 104.0 - 112.0, view.y + view.h - 52.0, 104.0, 40.0)
}

const BODY: Rgba = Rgba::rgb(44, 47, 56);
const CANVAS: Rgba = Rgba::rgb(26, 28, 34);
const LIGHT: Rgba = Rgba::rgb(238, 240, 246);

fn badge_color(badge: &str) -> Rgba {
    match badge {
        "Error" => Rgba::rgb(170, 52, 48),
        "Needs input" => Rgba::rgb(150, 104, 34),
        _ => Rgba::rgb(38, 118, 78),
    }
}

impl App {
    /// "Logic" on the Scene view: opens the selected object's logic.
    pub(in crate::launcher_app) fn logic_entry(&mut self, f: &mut Frame, r: R) {
        if self.editor.selected.is_none() {
            return;
        }
        let k = self.k;
        let hit = k.hit(f, "##logic", r.x, r.y, r.w, r.h);
        f.fill_rect(r.x, r.y, r.w, r.h, k.l.accent.mix(Rgba::rgb(0, 0, 0), if hit.held { 0.2 } else { 0.0 }), radius::PILL);
        f.icon(Icon::Sparkle, r.x + 22.0, r.y + r.h * 0.5, 18.0, k.l.on_accent);
        k.strong(f, r.x + 38.0, r.y + 11.0, "Logic", k.l.on_accent, text::BODY - 1.0);
        if hit.pressed {
            self.editor.logic_open();
            self.haptic(0);
        }
    }

    /// The logic editor over the editor's page at (x, y), `w` x `h`; `top` is how far the notch reaches in.
    pub(in crate::launcher_app) fn logic_screen(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, top: f32) {
        let l = self.k.l;
        f.fill_rect(x, y, w, h, l.page, 0.0);
        let bar = R::new(x, y + top, w, 56.0);
        let below = bar.y + bar.h;
        let wide = w >= super::layout::SPLIT_MIN_WIDTH;
        let selected = self.editor.logic.as_ref().and_then(|lg| lg.selected);
        let sheet = self.editor.logic.as_ref().map(|lg| lg.sheet).unwrap_or_default();
        // a selected block's settings: a side panel on a tablet, the lower part of a phone's screen
        let panel = selected.filter(|_| sheet == LogicSheet::None).map(|_| {
            if wide {
                R::new(x + w - 360.0, below, 360.0, y + h - below)
            } else {
                let ph = ((y + h - below) * 0.44).max(260.0);
                R::new(x, y + h - ph, w, ph)
            }
        });
        let canvas = match panel {
            Some(p) if wide => R::new(x, below, w - p.w, y + h - below),
            Some(p) => R::new(x, below, w, p.y - below),
            None => R::new(x, below, w, y + h - below),
        };
        self.logic_canvas(f, canvas, sheet == LogicSheet::None);
        if let Some(p) = panel {
            self.logic_panel(f, p, wide);
        }
        self.logic_bar(f, bar);
        match sheet {
            LogicSheet::Blocks => self.logic_blocks_sheet(f, x, y, w, h),
            LogicSheet::Recipes => self.logic_recipes_sheet(f, x, y, w, h),
            LogicSheet::Menu(id) => self.logic_menu_sheet(f, x, y, w, h, id),
            LogicSheet::None => {}
        }
        if f.back_pressed() {
            match self.editor.logic.as_mut() {
                Some(lg) if lg.sheet != LogicSheet::None => lg.sheet = LogicSheet::None,
                _ => self.editor.logic_close(),
            }
        }
    }

    /// The bar: Back to the scene, "Logic: <object>" with its problem count, Undo, Redo and Play. The page's colour reaches up
    /// under the notch.
    fn logic_bar(&mut self, f: &mut Frame, r: R) {
        let (k, cy) = (self.k, r.y + r.h * 0.5);
        let l = k.l;
        let under_notch = R::new(r.x, r.y - 200.0, r.w, r.h + 200.0);
        f.fill_rect(under_notch.x, under_notch.y, under_notch.w, under_notch.h, l.page, 0.0);
        f.fill_rect(r.x, cy + r.h * 0.5 - 1.0, r.w, 1.0, l.line, 0.0);
        if k.icon_button(f, "##lgback", r.x + 28.0, cy, 44.0, Icon::ChevronLeft, l.text, None, true) {
            self.editor.logic_close();
            return;
        }
        let mut bx = r.x + r.w - 30.0;
        let mut pressed = None;
        if k.icon_button(f, "##lgplay", bx, cy, 44.0, Icon::Play, l.on_accent, Some(l.success), true) {
            pressed = Some("play");
        }
        bx -= 48.0;
        for (id, icon, on) in [("redo", Icon::Redo, self.editor.can_redo), ("undo", Icon::Undo, self.editor.can_undo)] {
            if k.icon_button(f, &format!("##lg{}", id), bx, cy, 44.0, icon, l.text, None, on) {
                pressed = Some(id);
            }
            bx -= 46.0;
        }
        let name = self.editor.logic.as_ref().map(|lg| lg.object_name.clone()).unwrap_or_default();
        let tx = r.x + 54.0;
        let tw = (bx + 20.0 - tx).max(40.0);
        let title = style::fit(&format!("Logic: {}", name), tw, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, tx, cy - 17.0, &title, l.text, text::HEADLINE);
        let problems = self.editor.logic.as_ref().map(|lg| lg.graph.problems.len()).unwrap_or(0);
        let (state, c) = if problems > 0 {
            (format!("{} problem{}", problems, if problems == 1 { "" } else { "s" }), l.danger)
        } else {
            ("Visual Script".to_string(), l.dim)
        };
        f.fill_circle(tx + 4.0, cy + 12.0, 3.5, c);
        f.draw_text(tx + 12.0, cy + 4.0, &state, l.dim, text::CAPTION + 0.5);
        match pressed {
            Some("play") => {
                if self.editor.play_start() {
                    self.haptic(0);
                }
            }
            Some("undo") => {
                self.editor.logic_undo();
            }
            Some("redo") => {
                self.editor.logic_redo();
            }
            _ => {}
        }
    }

    fn logic_canvas(&mut self, f: &mut Frame, v: R, live: bool) {
        let k = self.k;
        let l = k.l;
        let Some(mut lg) = self.editor.logic.take() else { return };
        lg.view = (v.w, v.h);
        lg.cam.ox = v.x;
        lg.cam.oy = v.y;
        if lg.refit {
            lg.cam.fit(&lg.graph, v.w, v.h - 70.0);
            lg.refit = false;
        }
        // the buttons over the canvas (their presses are not touches on the graph)
        let add = R::new(v.x + v.w - 156.0, v.y + v.h - 60.0, 144.0, 48.0);
        let recipes = R::new(v.x + 12.0, v.y + v.h - 60.0, 128.0, 48.0);
        let fit = R::new(recipes.x + recipes.w + (add.x - recipes.x - recipes.w - 44.0) * 0.5, v.y + v.h - 58.0, 44.0, 44.0); // Show all, between them
        let (px, py, down) = f.pointer();
        let on_button = [add, recipes, fit].iter().any(|r| r.contains(px, py));
        let mut acts = Vec::new();
        if live && !k.blocked {
            let g = f.gesture();
            let input = TouchIn {
                x: px,
                y: py,
                down,
                inside: v.contains(px, py) && !on_button,
                now: self.now,
                pinch: g.pinch,
                pinch_delta: g.pinch_delta,
                center: g.center,
                wheel: if v.contains(px, py) { g.wheel } else { 0.0 },
            };
            acts = lg.touch.step(&input, &lg.graph, &lg.cam);
        }
        let _ = k.hit(f, "##logiccanvas", v.x, v.y, v.w, v.h);
        // what the fingers did: the view and the drags at once; the graph's changes after it is put back
        let mut todo: Vec<Act> = Vec::new();
        for a in acts {
            match a {
                Act::Pan(dx, dy) => {
                    lg.cam.pan_x += dx;
                    lg.cam.pan_y += dy;
                }
                Act::Zoom(z, cx, cy) => lg.cam.zoom_about(z, cx, cy),
                Act::Select(id) => {
                    if lg.selected != Some(id) {
                        lg.fields.clear();
                    }
                    lg.selected = Some(id);
                }
                Act::Clear => lg.selected = None,
                Act::Move(id, dx, dy) => {
                    let (mx, my) = lg.moving.filter(|m| m.0 == id).map(|m| (m.1, m.2)).unwrap_or((0.0, 0.0));
                    lg.moving = Some((id, mx + dx / lg.cam.zoom, my + dy / lg.cam.zoom));
                }
                Act::WireStart(p) => lg.wire = Some((p, px, py)),
                Act::WireMove(x, y) => {
                    if let Some(w) = lg.wire.as_mut() {
                        w.1 = x;
                        w.2 = y;
                    }
                }
                Act::WireCancel => lg.wire = None,
                other => todo.push(other),
            }
        }
        // ---- draw ----
        f.clipped(v.x, v.y, v.w, v.h, |f| {
            f.fill_rect(v.x, v.y, v.w, v.h, CANVAS, 0.0);
            draw_grid(f, v, &lg.cam);
            draw_graph(f, &lg, l);
        });
        if lg.graph.blocks.is_empty() {
            let msg = "This object has no logic yet. Start from a recipe, or add a block such as On Start.";
            let pw = (v.w - 64.0).min(320.0);
            let ph = k.para_height(f, msg, text::BODY, pw);
            let (bx, by) = (v.x + (v.w - pw) * 0.5, v.y + v.h * 0.3);
            f.fill_rect(bx - 16.0, by - 14.0, pw + 32.0, ph + 28.0, Rgba::rgba(255, 255, 255, 18), radius::MEDIUM);
            k.para_at(f, bx, by, msg, text::BODY, LIGHT, pw, true);
        }
        // the buttons
        let mut open = LogicSheet::None;
        if k.button_at(
            f,
            "##lgrecipes",
            recipes.x,
            recipes.y,
            recipes.w,
            recipes.h,
            "Recipes",
            Some(Icon::Sparkle),
            Variant::Secondary,
            live,
        ) {
            open = LogicSheet::Recipes;
        }
        if k.button_at(f, "##lgadd", add.x, add.y, add.w, add.h, "Add block", Some(Icon::Plus), Variant::Primary, live) {
            open = LogicSheet::Blocks;
        }
        if k.icon_button(
            f,
            "##lgfit",
            fit.x + fit.w * 0.5,
            fit.y + fit.h * 0.5,
            44.0,
            Icon::Eye,
            LIGHT,
            Some(Rgba::rgba(20, 22, 28, 190)),
            live,
        ) {
            lg.refit = true;
        }
        let moved = lg.moving;
        let wire_ends: Vec<Wire> = lg.graph.wires.clone();
        self.editor.logic = Some(lg);
        if open != LogicSheet::None {
            if let Some(lg) = self.editor.logic.as_mut() {
                lg.sheet = open;
                if open == LogicSheet::Blocks {
                    lg.search = Some(TextBox::new(64));
                    lg.topic = None;
                }
            }
            if open == LogicSheet::Recipes {
                self.editor.logic_recipes();
            }
            self.haptic(0);
        }
        for a in todo {
            match a {
                Act::Drop(id) => {
                    if let Some((mid, dx, dy)) = moved.filter(|m| m.0 == id) {
                        let at = self.editor.logic.as_ref().and_then(|lg| lg.graph.block(mid)).map(|b| (b.x + dx, b.y + dy));
                        if let Some((nx, ny)) = at {
                            self.editor.logic_place(mid, nx, ny);
                        }
                    }
                    if let Some(lg) = self.editor.logic.as_mut() {
                        lg.moving = None;
                    }
                }
                Act::Menu(id) => {
                    if let Some(lg) = self.editor.logic.as_mut() {
                        lg.sheet = LogicSheet::Menu(id);
                    }
                    self.haptic(1);
                }
                Act::TapWire(i) => {
                    if let Some(w) = wire_ends.get(i).copied() {
                        self.editor.logic_cut_wire(w);
                        self.haptic(0);
                    }
                }
                Act::Connect(a, b) => {
                    if let Some(lg) = self.editor.logic.as_mut() {
                        lg.wire = None;
                    }
                    if self.editor.logic_connect(a, b) {
                        self.haptic(1);
                    } else {
                        self.haptic(2);
                    }
                }
                _ => {}
            }
        }
        self.editor_said_logic();
    }

    fn editor_said_logic(&mut self) {
        if !self.editor.message.is_empty() {
            self.status = std::mem::take(&mut self.editor.message);
        }
    }

    /// The selected block's settings: what it does, its problem, its setting and typed values, Duplicate and Delete.
    fn logic_panel(&mut self, f: &mut Frame, r: R, wide: bool) {
        let l = self.k.l;
        let Some(b) = self.editor.logic.as_ref().and_then(|lg| lg.selected.and_then(|s| lg.graph.block(s).cloned())) else { return };
        f.fill_rect(r.x, r.y, r.w, r.h, l.elevated, if wide { 0.0 } else { radius::LARGE });
        f.fill_rect(r.x, r.y, if wide { 1.0 } else { r.w }, if wide { r.h } else { 1.0 }, l.line, 0.0);
        let pad = 14.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        // the header: its colour, title and badge; close
        f.fill_rect(r.x + pad, r.y + 16.0, 10.0, 22.0, b.color, 3.0);
        let tw = r.w - 2.0 * pad - 120.0;
        let title = style::fit(&b.title, tw, |s| f.measure(s, text::HEADLINE).0);
        k.strong(f, r.x + pad + 18.0, r.y + 16.0, &title, l.text, text::HEADLINE);
        k.badge(f, r.x + pad + 18.0 + k.width(f, &title, text::HEADLINE) + 8.0, r.y + 18.0, &b.badge, badge_color(&b.badge));
        if k.icon_button(f, "##lgpanelclose", r.x + r.w - pad - 20.0, r.y + 27.0, 40.0, Icon::Close, l.dim, None, true) {
            if let Some(lg) = self.editor.logic.as_mut() {
                lg.selected = None;
            }
            return;
        }
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 50.0);
        let mut send: Option<(Option<usize>, String)> = None;
        let mut act = None;
        f.scroll("##lgpanel", k.col + 8.0 + 2.0 * child_pad, r.h - 54.0, |f| {
            k.para(f, &b.sentence, text::BODY - 0.5, l.dim, k.col);
            if let Some(p) = &b.problem {
                f.reserve(k.col, space::XS);
                k.note(f, Icon::Info, l.danger, p);
            }
            // the setting
            if let Some(s) = b.setting.as_ref().filter(|s| s.editable) {
                k.label(
                    f,
                    if s.kind == "key" {
                        "Key"
                    } else if s.kind == "compare" {
                        "Compare"
                    } else {
                        "Setting"
                    },
                );
                let (x, y) = f.cursor();
                if s.kind == "compare" {
                    let shown = if b.arg.is_empty() { ">" } else { b.arg.as_str() };
                    if k.button_at(
                        f,
                        &format!("##lgcmp{}", b.id),
                        x,
                        y,
                        k.col,
                        44.0,
                        &format!("{}  \u{203a}", shown),
                        None,
                        Variant::Secondary,
                        true,
                    ) {
                        let i = COMPARE_SIGNS.iter().position(|c| *c == shown).map(|i| (i + 1) % COMPARE_SIGNS.len()).unwrap_or(0);
                        send = Some((None, COMPARE_SIGNS[i].to_string()));
                    }
                    f.reserve(k.col, 44.0 + space::S);
                } else if let Some(lg) = self.editor.logic.as_mut() {
                    let tb = lg.fields.entry(format!("arg{}", b.id)).or_insert_with(|| TextBox::with(256, &b.arg));
                    f.next_width(k.col);
                    if f.input_submit(
                        &format!("##lgarg{}", b.id),
                        if s.hint.is_empty() { "Type here" } else { &s.hint },
                        tb,
                        crate::InputKind::Text,
                    ) {
                        send = Some((None, tb.text()));
                    }
                    f.reserve(k.col, space::S);
                }
            }
            // the values typed on unwired inputs
            for (i, p) in b.inputs.iter().enumerate() {
                if p.wired {
                    continue;
                }
                let label = if p.needed { format!("{} (needed)", p.label) } else { p.label.clone() };
                k.label(f, &label);
                let (x, y) = f.cursor();
                if !p.choices.is_empty() {
                    let now = p.choices.iter().find(|(_, v)| *v == p.value).map(|c| c.0.clone()).unwrap_or_else(|| p.value.clone());
                    let shown = if now.is_empty() { p.choices[0].0.clone() } else { now };
                    if k.button_at(
                        f,
                        &format!("##lgch{}_{}", b.id, i),
                        x,
                        y,
                        k.col,
                        44.0,
                        &format!("{}  \u{203a}", shown),
                        None,
                        Variant::Secondary,
                        true,
                    ) {
                        if let Some(n) = next_choice(&p.choices, &p.value) {
                            send = Some((Some(i), n));
                        }
                    }
                    f.reserve(k.col, 44.0 + space::S);
                } else if let Some(lg) = self.editor.logic.as_mut() {
                    let tb = lg.fields.entry(format!("in{}_{}", b.id, i)).or_insert_with(|| TextBox::with(256, &p.value));
                    f.next_width(k.col);
                    let hint = if p.kind == "number" {
                        "0"
                    } else if p.kind == "key" {
                        "space, a, up ..."
                    } else {
                        "Type here"
                    };
                    if f.input_submit(&format!("##lgin{}_{}", b.id, i), hint, tb, crate::InputKind::Text) {
                        send = Some((Some(i), tb.text()));
                    }
                    f.reserve(k.col, space::S);
                }
            }
            if b.inputs.iter().any(|p| !p.wired && p.choices.is_empty())
                || b.setting.as_ref().is_some_and(|s| s.editable && s.kind != "compare")
            {
                let (cx, cy) = f.cursor();
                f.draw_text(cx + 2.0, cy, "Press Return on the keyboard to keep a typed value.", l.faint, text::CAPTION);
                f.reserve(k.col, text::CAPTION + space::M);
            }
            f.reserve(k.col, space::S);
            match k.button_pair(
                f,
                "##lgdupdel",
                ("Duplicate", None, Variant::Secondary),
                ("Delete", Some(Icon::Trash), Variant::Destructive),
            ) {
                Some(0) => act = Some(0),
                Some(_) => act = Some(1),
                None => {}
            }
            if k.button(f, "##lgdisc", "Take its wires away", None, Variant::Plain) {
                act = Some(2);
            }
            f.reserve(k.col, space::XL);
        });
        if let Some((input, value)) = send {
            match input {
                Some(i) => self.editor.logic_set_value(b.id, i, &value),
                None => self.editor.logic_set_setting(b.id, &value),
            };
        }
        match act {
            Some(0) => {
                self.editor.logic_duplicate(b.id);
            }
            Some(1) => {
                self.editor.logic_delete(b.id);
            }
            Some(_) => {
                self.editor.logic_disconnect(b.id);
            }
            None => {}
        }
        self.editor_said_logic();
    }

    /// A sheet from the bottom over the logic editor (a tablet: centred, at most 560 wide): its rectangle, the dim behind it
    /// drawn, true when the dim was tapped (close).
    #[allow(clippy::too_many_arguments)]
    fn logic_sheet_frame(&mut self, f: &mut Frame, id: &str, x: f32, y: f32, w: f32, h: f32, share: f32) -> (R, bool) {
        let l = self.k.l;
        let sw = w.min(560.0);
        let sh = (h * share).min(h - 60.0);
        let r = R::new(x + (w - sw) * 0.5, y + h - sh, sw, sh);
        f.fill_rect(x, y, w, h, l.scrim, 0.0);
        let scrim = self.k.hit(f, &format!("{}scrim", id), x, y, w, r.y - y);
        f.fill_rect(r.x, r.y, r.w, r.h + 20.0, l.elevated, radius::LARGE);
        f.fill_rect(r.x + r.w * 0.5 - 18.0, r.y + 8.0, 36.0, 5.0, l.line, 3.0);
        (r, scrim.pressed)
    }

    fn logic_close_sheet(&mut self) {
        if let Some(lg) = self.editor.logic.as_mut() {
            lg.sheet = LogicSheet::None;
        }
    }

    /// The Add Block list: a search box, then the starter blocks and every topic, or a topic's blocks, or what the search found.
    fn logic_blocks_sheet(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32) {
        self.editor.logic_palette();
        let (r, closed) = self.logic_sheet_frame(f, "##lgblocks", x, y, w, h, 0.74);
        if closed {
            self.logic_close_sheet();
            return;
        }
        let l = self.k.l;
        let pad = 16.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        k.strong(f, r.x + pad, r.y + 22.0, "Add a block", l.text, text::TITLE - 2.0);
        if k.icon_button(f, "##lgblocksclose", r.x + r.w - pad - 20.0, r.y + 34.0, 40.0, Icon::Close, l.dim, None, true) {
            self.logic_close_sheet();
            return;
        }
        let Some(mut lg) = self.editor.logic.take() else { return };
        let joined = lg.selected.and_then(|s| lg.graph.block(s)).map(|b| b.title.clone());
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 60.0);
        let mut picked: Option<(String, String)> = None;
        let mut topic: Option<Option<String>> = None;
        f.scroll("##lgblocklist", k.col + 8.0 + 2.0 * child_pad, r.h - 64.0, |f| {
            let search = lg.search.get_or_insert_with(|| TextBox::new(64));
            f.next_width(k.col);
            f.input("##lgsearch", "Search blocks (jump, score, move ...)", search, false);
            let typed = !search.text().trim().is_empty();
            f.reserve(k.col, space::S);
            if let Some(t) = &joined {
                k.note(f, Icon::Info, l.info, &format!("The new block joins {} when a plug fits.", t));
            }
            if !typed && lg.topic.is_some() && k.button(f, "##lgalltopics", "\u{2039}  All topics", None, Variant::Plain) {
                topic = Some(None);
            }
            if typed || lg.topic.is_some() || !lg.rows.is_empty() {
                let heading = if typed {
                    "Found"
                } else if let Some(t) = &lg.topic {
                    t.as_str()
                } else {
                    "Starter blocks"
                };
                k.section(f, heading, None);
                if lg.rows.is_empty() {
                    k.label(f, "No block has those words. Try other words.");
                }
                let rows: Vec<Row> = lg.rows.iter().map(|b| Row::new(b.title.clone()).sub(b.help.clone())).collect();
                if let Some(i) = k.group(f, "##lgrows", &rows) {
                    picked = Some((lg.rows[i].kind.clone(), lg.rows[i].title.clone()));
                }
            }
            if !typed && lg.topic.is_none() {
                k.section(f, "All topics", None);
                let rows: Vec<Row> =
                    lg.topics.iter().map(|t| Row::new(t.0.clone()).sub(t.1.clone()).value(t.2.to_string()).chevron()).collect();
                if let Some(i) = k.group(f, "##lgtopics", &rows) {
                    topic = Some(Some(lg.topics[i].0.clone()));
                }
            }
            f.reserve(k.col, space::XXL);
        });
        if let Some(t) = topic {
            lg.topic = t;
        }
        self.editor.logic = Some(lg);
        if let Some((kind, title)) = picked {
            self.logic_close_sheet();
            if self.editor.logic_add_block(&kind, &title) {
                self.haptic(0);
            }
            self.editor_said_logic();
        }
    }

    /// The recipes: a whole job in one tap.
    fn logic_recipes_sheet(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32) {
        let (r, closed) = self.logic_sheet_frame(f, "##lgrec", x, y, w, h, 0.7);
        if closed {
            self.logic_close_sheet();
            return;
        }
        let l = self.k.l;
        let pad = 16.0;
        let k = self.k.with_col(r.w - 2.0 * pad - 8.0);
        k.strong(f, r.x + pad, r.y + 22.0, "Start from a recipe", l.text, text::TITLE - 2.0);
        if k.icon_button(f, "##lgrecclose", r.x + r.w - pad - 20.0, r.y + 34.0, 40.0, Icon::Close, l.dim, None, true) {
            self.logic_close_sheet();
            return;
        }
        let recipes = self.editor.logic.as_ref().map(|lg| lg.recipes.clone()).unwrap_or_default();
        let child_pad = self.child_pad;
        f.set_cursor(r.x + pad - child_pad, r.y + 60.0);
        let mut picked = None;
        f.scroll("##lgreclist", k.col + 8.0 + 2.0 * child_pad, r.h - 64.0, |f| {
            k.para(f, "A recipe puts ready blocks on this object's logic. Change their values afterwards.", text::BODY - 1.0, l.dim, k.col);
            f.reserve(k.col, space::S);
            let rows: Vec<Row> = recipes
                .iter()
                .map(|rc| {
                    let sub = if rc.needs.is_empty() { rc.blurb.clone() } else { format!("{} {}", rc.blurb, rc.needs) };
                    Row::new(rc.name.clone()).icon(Icon::Sparkle, l.accent).sub(sub)
                })
                .collect();
            picked = k.group(f, "##lgrecrows", &rows);
            f.reserve(k.col, space::XXL);
        });
        if let Some(i) = picked {
            self.logic_close_sheet();
            if self.editor.logic_add_recipe(i) {
                self.haptic(1);
            }
            self.editor_said_logic();
        }
    }

    /// A block's menu (a long press on it).
    fn logic_menu_sheet(&mut self, f: &mut Frame, x: f32, y: f32, w: f32, h: f32, id: i32) {
        let title = self.editor.logic.as_ref().and_then(|lg| lg.graph.block(id)).map(|b| b.title.clone()).unwrap_or_default();
        let (r, closed) = self.logic_sheet_frame(f, "##lgmenu", x, y, w, h, (300.0 / h.max(1.0)).min(0.9));
        if closed {
            self.logic_close_sheet();
            return;
        }
        let l = self.k.l;
        let pad = 16.0;
        let k = self.k.with_col(r.w - 2.0 * pad);
        k.strong(f, r.x + pad, r.y + 20.0, &title, l.text, text::HEADLINE);
        let mut by = r.y + 56.0;
        let items: [(&str, Option<Icon>, Variant); 4] = [
            ("Duplicate", None, Variant::Secondary),
            ("Take its wires away", None, Variant::Secondary),
            ("Delete", Some(Icon::Trash), Variant::Destructive),
            ("Cancel", None, Variant::Plain),
        ];
        let mut chosen = None;
        for (i, (label, icon, v)) in items.iter().enumerate() {
            if k.button_at(f, &format!("##lgm{}", i), r.x + pad, by, k.col, BUTTON_H, label, *icon, *v, true) {
                chosen = Some(i);
            }
            by += BUTTON_H + space::S;
        }
        if let Some(i) = chosen {
            self.logic_close_sheet();
            match i {
                0 => {
                    self.editor.logic_duplicate(id);
                }
                1 => {
                    self.editor.logic_disconnect(id);
                }
                2 => {
                    self.editor.logic_delete(id);
                }
                _ => {}
            }
            self.editor_said_logic();
        }
    }
}

/// The canvas's grid: a line every 40 graph units, each fifth stronger.
fn draw_grid(f: &mut Frame, v: R, cam: &Camera) {
    let step = 40.0 * cam.zoom;
    if step < 8.0 {
        return;
    }
    let (wx0, wy0) = cam.to_world(v.x, v.y);
    let mut i = (wx0 / 40.0).floor() as i64;
    loop {
        let (sx, _) = cam.to_screen(i as f32 * 40.0, 0.0);
        if sx > v.x + v.w {
            break;
        }
        let c = if i % 5 == 0 { Rgba::rgba(255, 255, 255, 22) } else { Rgba::rgba(255, 255, 255, 10) };
        f.fill_rect(sx, v.y, 1.0, v.h, c, 0.0);
        i += 1;
    }
    let mut j = (wy0 / 40.0).floor() as i64;
    loop {
        let (_, sy) = cam.to_screen(0.0, j as f32 * 40.0);
        if sy > v.y + v.h {
            break;
        }
        let c = if j % 5 == 0 { Rgba::rgba(255, 255, 255, 22) } else { Rgba::rgba(255, 255, 255, 10) };
        f.fill_rect(v.x, sy, v.w, 1.0, c, 0.0);
        j += 1;
    }
}

/// A block as drawn: moved by the drag in progress.
fn shown(lg: &Logic, b: &Block) -> Block {
    let mut b = b.clone();
    if let Some((id, dx, dy)) = lg.moving {
        if id == b.id {
            b.x += dx;
            b.y += dy;
        }
    }
    b
}

fn draw_text_fit(f: &mut Frame, x: f32, y: f32, s: &str, c: Rgba, size: f32, w: f32) {
    if size < 6.0 || w < 8.0 {
        return;
    }
    let t = style::fit(s, w, |t| f.measure(t, size).0);
    f.draw_text(x, y, &t, c, size);
}

/// The wires, then the blocks, then a wire being dragged.
fn draw_graph(f: &mut Frame, lg: &Logic, l: style::Look) {
    let blocks: Vec<Block> = lg.graph.blocks.iter().map(|b| shown(lg, b)).collect();
    let g = Graph { blocks, wires: lg.graph.wires.clone(), problems: Vec::new() };
    let cam = &lg.cam;
    let z = cam.zoom;
    // wires
    for w in &g.wires {
        let (a, b) = Graph::wire_pins(w);
        let (Some(pa), Some(pb)) = (pin_screen(&g, cam, a), pin_screen(&g, cam, b)) else { continue };
        let hot = lg.selected.is_some_and(|s| s == w.from || s == w.to);
        let c = if w.exec {
            if hot {
                Rgba::rgb(255, 255, 255)
            } else {
                Rgba::rgb(200, 204, 214)
            }
        } else {
            g.block(w.from).and_then(|b| b.outputs.get(w.pin)).map(|p| p.color).unwrap_or(Rgba::rgb(185, 185, 195))
        };
        let thick = (if hot { 3.4 } else { 2.6 }) * z.max(0.7);
        for s in curve(pa, pb, z, 20).windows(2) {
            f.line(s[0].0, s[0].1, s[1].0, s[1].1, c, thick);
        }
    }
    // blocks
    for b in &g.blocks {
        let (w, h) = b.size();
        let (sx, sy) = cam.to_screen(b.x, b.y);
        let (sw, sh) = (w * z, h * z);
        let round = 10.0 * z;
        let sel = lg.selected == Some(b.id);
        f.fill_rect(sx + 3.0, sy + 4.0, sw, sh, Rgba::rgba(0, 0, 0, 80), round);
        f.fill_rect(sx, sy, sw, sh, BODY, round);
        f.fill_rect(sx, sy, sw, HEAD_H * z, b.color, round);
        f.fill_rect(sx, sy + HEAD_H * z - round, sw, round, b.color, 0.0);
        let pad = 10.0 * z;
        // the badge, the title and the sentence
        let bs = 11.0 * z;
        let (bw, _) = f.measure(&b.badge, bs);
        let bw = bw + 12.0 * z;
        if bs >= 6.0 {
            f.fill_rect(sx + sw - pad - bw, sy + 7.0 * z, bw, bs + 8.0 * z, badge_color(&b.badge), 5.0 * z);
            f.draw_text(sx + sw - pad - bw + 6.0 * z, sy + 10.0 * z, &b.badge, Rgba::rgb(255, 248, 240), bs);
        }
        draw_text_fit(f, sx + pad, sy + 7.0 * z, &b.title, Rgba::rgb(252, 252, 254), 15.0 * z, sw - 2.0 * pad - bw - 6.0 * z);
        let warn = b.badge == "Needs input";
        draw_text_fit(
            f,
            sx + pad,
            sy + 30.0 * z,
            &b.sentence,
            if warn { Rgba::rgb(255, 214, 160) } else { Rgba::rgba(236, 240, 248, 215) },
            11.5 * z,
            sw - 2.0 * pad,
        );
        // the setting
        let mut ry = sy + HEAD_H * z;
        if let Some(s) = &b.setting {
            f.fill_rect(sx + pad, ry + 4.0 * z, sw - 2.0 * pad, SETTING_H * z - 8.0 * z, CANVAS, 4.0 * z);
            let t = if s.shown.is_empty() { s.hint.clone() } else { s.shown.clone() };
            draw_text_fit(
                f,
                sx + pad + 6.0 * z,
                ry + 9.0 * z,
                &t,
                if s.shown.is_empty() { l.faint } else { LIGHT },
                12.5 * z,
                sw - 2.0 * pad - 12.0 * z,
            );
            ry += SETTING_H * z;
        }
        // the plugs and their names (a value typed on an unwired input shows after it)
        let fs = 12.5 * z;
        let pr = 7.0 * z.max(0.6);
        for p in b.pins() {
            let (wx, wy) = b.pin_pos(p);
            let (px, py) = cam.to_screen(wx, wy);
            let (label, color, filled, needed) = match (p.output, p.exec) {
                (_, true) => {
                    let lbl = if p.output { b.exec_out.get(p.index).cloned().unwrap_or_default() } else { String::new() };
                    let filled = g.wires.iter().any(|w| {
                        let (a, c) = Graph::wire_pins(w);
                        a == p || c == p
                    });
                    (lbl, Rgba::rgb(236, 238, 244), filled, false)
                }
                (false, false) => {
                    let ip = &b.inputs[p.index];
                    let lbl = if !ip.wired && !ip.value.is_empty() { format!("{} = {}", ip.label, ip.value) } else { ip.label.clone() };
                    (lbl, ip.color, ip.wired, ip.needed)
                }
                (true, false) => {
                    let op = &b.outputs[p.index];
                    (op.label.clone(), op.color, true, false)
                }
            };
            if p.exec {
                // a flow plug: a small arrow
                let t = pr * 1.1;
                let c = color;
                f.line(px - t * 0.6, py - t, px + t * 0.8, py, c, 2.4 * z.max(0.7));
                f.line(px + t * 0.8, py, px - t * 0.6, py + t, c, 2.4 * z.max(0.7));
                if filled {
                    f.fill_circle(px, py, t * 0.45, c);
                }
            } else if filled {
                f.fill_circle(px, py, pr, color);
            } else {
                f.fill_circle(px, py, pr, BODY);
                f.stroke_circle(px, py, pr, color, 2.0 * z.max(0.7));
            }
            if needed {
                f.stroke_circle(px, py, pr + 3.5 * z, Rgba::rgb(255, 90, 80), 2.0 * z.max(0.7));
            }
            if !label.is_empty() && fs >= 6.0 {
                let room = sw * 0.5 - pr * 2.0 - 4.0 * z;
                let room = if b.outputs.is_empty() && b.exec_out.is_empty() || b.inputs.is_empty() && !b.exec_in {
                    sw - pr * 4.0 - 4.0 * z
                } else {
                    room
                };
                let t = style::fit(&label, room, |s| f.measure(s, fs).0);
                let (tw, _) = f.measure(&t, fs);
                let tx = if p.output { px - pr * 2.0 - tw } else { px + pr * 2.0 };
                f.draw_text(tx, py - fs * 0.62, &t, LIGHT, fs);
            }
        }
        let _ = ry;
        // the problem band
        if let Some(pm) = &b.problem {
            let by = sy + sh - BAND_H * z - 4.0 * z;
            f.fill_rect(sx + 3.0 * z, by, sw - 6.0 * z, BAND_H * z, Rgba::rgba(150, 46, 44, 235), 6.0 * z);
            draw_text_fit(f, sx + pad, by + 7.0 * z, pm, Rgba::rgb(255, 236, 228), 11.5 * z, sw - 2.0 * pad);
        }
        let (oc, ot) = if sel {
            (l.accent, 3.0)
        } else if b.problem.is_some() {
            (Rgba::rgb(235, 80, 70), 2.0)
        } else {
            (Rgba::rgba(255, 255, 255, 30), 1.0)
        };
        f.stroke_rect(sx, sy, sw, sh, oc, round, ot);
    }
    // a wire being dragged: from its plug to the finger, or to the plug it would join
    if let Some((from, fx, fy)) = lg.wire {
        if let Some(a) = pin_screen(&g, cam, from) {
            let snap = snap_target(&g, cam, from, fx, fy);
            let end = snap.and_then(|p| pin_screen(&g, cam, p)).unwrap_or((fx, fy));
            let (p0, p1) = if from.output { (a, end) } else { (end, a) };
            for s in curve(p0, p1, z, 20).windows(2) {
                f.line(s[0].0, s[0].1, s[1].0, s[1].1, l.accent, 3.0);
            }
            // where it may go: every plug that fits gets a ring; the one it would join a bigger one
            for b in &g.blocks {
                for p in b.pins().into_iter().filter(|p| fits(from, *p)) {
                    if let Some((px, py)) = pin_screen(&g, cam, p) {
                        let on = snap == Some(p);
                        f.stroke_circle(
                            px,
                            py,
                            if on { 16.0 } else { 11.0 },
                            l.accent.alpha(if on { 1.0 } else { 0.5 }),
                            if on { 3.0 } else { 1.5 },
                        );
                    }
                }
            }
            f.fill_circle(fx, fy, 8.0, l.accent);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn block(id: i32, x: f32, y: f32, exec_in: bool, outs: usize, ins: usize, data_out: usize) -> Block {
        Block {
            id,
            title: format!("B{}", id),
            badge: "Ready".into(),
            x,
            y,
            exec_in,
            exec_out: vec![String::new(); outs],
            inputs: (0..ins).map(|i| Plug { label: format!("in{}", i), ..Default::default() }).collect(),
            outputs: (0..data_out).map(|i| Plug { label: format!("out{}", i), ..Default::default() }).collect(),
            ..Default::default()
        }
    }

    fn two() -> Graph {
        // On Start (a flow out) at (0, 0); Print (flow in and out, one value in) at (400, 0); a value maker at (0, 200)
        Graph {
            blocks: vec![block(1, 0.0, 0.0, false, 1, 0, 0), block(2, 400.0, 0.0, true, 1, 1, 0), block(3, 0.0, 200.0, false, 0, 0, 1)],
            wires: vec![Wire { exec: true, from: 1, pin: 0, to: 2, to_pin: 0 }],
            problems: vec![],
        }
    }
    fn cam() -> Camera {
        Camera { ox: 0.0, oy: 0.0, pan_x: 0.0, pan_y: 0.0, zoom: 1.0 }
    }

    #[test]
    fn plugs_sit_on_their_rows() {
        let g = two();
        let print = g.block(2).unwrap();
        // flow in is row 0, the value input row 1; the flow out row 0 on the right
        assert_eq!(print.pin_pos(PinRef { block: 2, output: false, exec: true, index: 0 }), (400.0, HEAD_H + ROW * 0.5));
        assert_eq!(print.pin_pos(PinRef { block: 2, output: false, exec: false, index: 0 }), (400.0, HEAD_H + ROW * 1.5));
        assert_eq!(print.pin_pos(PinRef { block: 2, output: true, exec: true, index: 0 }), (400.0 + BLOCK_W, HEAD_H + ROW * 0.5));
        assert_eq!(print.rows(), 2);
        let mut p = print.clone();
        p.problem = Some("x".into());
        p.setting = Some(Setting::default());
        assert_eq!(p.size().1, print.size().1 + BAND_H + SETTING_H);
        assert_eq!(p.pin_pos(PinRef { block: 2, output: false, exec: true, index: 0 }).1, HEAD_H + SETTING_H + ROW * 0.5);
    }

    #[test]
    fn a_finger_finds_a_plug_within_its_reach_at_any_zoom() {
        let g = two();
        for zoom in [0.4f32, 1.0, 2.0] {
            let c = Camera { zoom, ..cam() };
            let want = PinRef { block: 1, output: true, exec: true, index: 0 };
            let (px, py) = pin_screen(&g, &c, want).unwrap();
            assert_eq!(pin_at(&g, &c, px + PIN_REACH - 2.0, py), Some(want), "zoom {}", zoom);
            assert_eq!(pin_at(&g, &c, px + 15.0, py + 15.0), Some(want));
            assert_eq!(pin_at(&g, &c, px + PIN_REACH + 4.0, py), None);
        }
        // the nearest of two plugs wins
        let c = cam();
        let a = pin_screen(&g, &c, PinRef { block: 2, output: false, exec: true, index: 0 }).unwrap();
        let b = pin_screen(&g, &c, PinRef { block: 2, output: false, exec: false, index: 0 }).unwrap();
        assert_eq!(pin_at(&g, &c, a.0, a.1 + 4.0).map(|p| p.exec), Some(true));
        assert_eq!(pin_at(&g, &c, b.0, b.1 - 4.0).map(|p| p.exec), Some(false));
    }

    #[test]
    fn a_dragged_wire_snaps_to_the_nearest_plug_that_fits() {
        let g = two();
        let c = cam();
        let from = PinRef { block: 3, output: true, exec: false, index: 0 }; // a value out
        let value_in = PinRef { block: 2, output: false, exec: false, index: 0 };
        let (vx, vy) = pin_screen(&g, &c, value_in).unwrap();
        // let go 40 points away: still joined (the magnet); a flow plug nearer does not take a value wire
        assert_eq!(snap_target(&g, &c, from, vx - 30.0, vy + 25.0), Some(value_in));
        let flow_in = pin_screen(&g, &c, PinRef { block: 2, output: false, exec: true, index: 0 }).unwrap();
        assert_eq!(snap_target(&g, &c, from, flow_in.0, flow_in.1), Some(value_in));
        assert_eq!(snap_target(&g, &c, from, vx - SNAP - 10.0, vy), None);
        // the reverse: from an input to an output; never onto its own block
        assert_eq!(snap_target(&g, &c, value_in, 0.0 + BLOCK_W, 200.0 + HEAD_H + ROW * 0.5), Some(from));
        let own = PinRef { block: 2, output: true, exec: true, index: 0 };
        assert!(!fits(PinRef { block: 2, output: false, exec: true, index: 0 }, own));
    }

    #[test]
    fn a_tap_near_a_wire_takes_it_and_not_far_away() {
        let g = two();
        let c = cam();
        let a = pin_screen(&g, &c, PinRef { block: 1, output: true, exec: true, index: 0 }).unwrap();
        let b = pin_screen(&g, &c, PinRef { block: 2, output: false, exec: true, index: 0 }).unwrap();
        // both ends are level: the curve is a straight line between them
        let mid = ((a.0 + b.0) * 0.5, a.1);
        assert_eq!(wire_at(&g, &c, mid.0, mid.1 + WIRE_REACH - 3.0), Some(0));
        assert_eq!(wire_at(&g, &c, mid.0, mid.1 + 60.0), None);
        let pts = curve(a, b, 1.0, 20);
        assert_eq!(pts.len(), 21);
        assert_eq!(pts[0], a);
        assert!((pts[20].0 - b.0).abs() < 1e-3 && (pts[20].1 - b.1).abs() < 1e-3);
        assert!((seg_distance(5.0, 3.0, (0.0, 0.0), (10.0, 0.0)) - 3.0).abs() < 1e-5);
    }

    #[test]
    fn zoom_keeps_the_point_under_the_fingers() {
        let mut c = Camera { ox: 10.0, oy: 50.0, pan_x: 7.0, pan_y: -3.0, zoom: 1.0 };
        let before = c.to_world(200.0, 300.0);
        c.zoom_about(1.7, 200.0, 300.0);
        let after = c.to_world(200.0, 300.0);
        assert!((before.0 - after.0).abs() < 1e-3 && (before.1 - after.1).abs() < 1e-3);
        c.zoom_about(100.0, 0.0, 0.0);
        assert_eq!(c.zoom, MAX_ZOOM);
        // fit: every block inside the canvas
        let g = two();
        let mut c = Camera { ox: 0.0, oy: 0.0, ..Default::default() };
        c.fit(&g, 700.0, 600.0);
        let (x0, y0, x1, y1) = g.bounds().unwrap();
        let (a, b) = (c.to_screen(x0, y0), c.to_screen(x1, y1));
        assert!(a.0 >= 0.0 && a.1 >= 0.0 && b.0 <= 700.0 && b.1 <= 600.0, "{:?} {:?}", a, b);
        // a phone too narrow for it all: still readable, the rest a slide away
        c.fit(&g, 300.0, 600.0);
        assert_eq!(c.zoom, FIT_MIN_ZOOM);
    }

    fn at(x: f32, y: f32, down: bool, now: f64) -> TouchIn {
        TouchIn { x, y, down, inside: true, now, ..Default::default() }
    }

    #[test]
    fn touches_become_actions() {
        let g = two();
        let c = cam();
        // a tap on a block selects it
        let mut t = LogicTouch::default();
        assert!(t.step(&at(450.0, 20.0, true, 0.0), &g, &c).is_empty());
        assert_eq!(t.step(&at(451.0, 21.0, false, 0.1), &g, &c), vec![Act::Select(2)]);
        // a drag of a block moves it, and letting go keeps it
        let mut t = LogicTouch::default();
        t.step(&at(450.0, 20.0, true, 0.0), &g, &c);
        assert_eq!(t.step(&at(480.0, 20.0, true, 0.1), &g, &c), vec![Act::Select(2), Act::Move(2, 30.0, 0.0)]);
        assert_eq!(t.step(&at(490.0, 25.0, true, 0.2), &g, &c), vec![Act::Move(2, 10.0, 5.0)]);
        assert_eq!(t.step(&at(490.0, 25.0, false, 0.3), &g, &c), vec![Act::Drop(2)]);
        // a still press opens the block's menu
        let mut t = LogicTouch::default();
        t.step(&at(450.0, 20.0, true, 0.0), &g, &c);
        assert!(t.step(&at(451.0, 20.0, true, 0.3), &g, &c).is_empty());
        assert_eq!(t.step(&at(451.0, 20.0, true, 0.6), &g, &c), vec![Act::Select(2), Act::Menu(2)]);
        assert!(t.step(&at(451.0, 20.0, false, 0.7), &g, &c).is_empty());
        // one finger on empty space slides the canvas; a tap there clears, or takes the wire under it
        let mut t = LogicTouch::default();
        t.step(&at(700.0, 500.0, true, 0.0), &g, &c);
        assert_eq!(t.step(&at(720.0, 490.0, true, 0.1), &g, &c), vec![Act::Pan(20.0, -10.0)]);
        assert!(t.step(&at(720.0, 490.0, false, 0.2), &g, &c).is_empty());
        let mut t = LogicTouch::default();
        t.step(&at(700.0, 500.0, true, 0.0), &g, &c);
        assert_eq!(t.step(&at(700.0, 500.0, false, 0.1), &g, &c), vec![Act::Clear]);
        let a = pin_screen(&g, &c, PinRef { block: 1, output: true, exec: true, index: 0 }).unwrap();
        let mut t = LogicTouch::default();
        t.step(&at(a.0 + 80.0, a.1 + 5.0, true, 0.0), &g, &c);
        assert_eq!(t.step(&at(a.0 + 80.0, a.1 + 5.0, false, 0.1), &g, &c), vec![Act::TapWire(0)]);
        // a drag from a plug wires it where it is let go
        let from = PinRef { block: 3, output: true, exec: false, index: 0 };
        let (fx, fy) = pin_screen(&g, &c, from).unwrap();
        let to = pin_screen(&g, &c, PinRef { block: 2, output: false, exec: false, index: 0 }).unwrap();
        let mut t = LogicTouch::default();
        assert_eq!(t.step(&at(fx + 10.0, fy, true, 0.0), &g, &c), vec![Act::WireStart(from), Act::WireMove(fx + 10.0, fy)]);
        assert_eq!(t.wiring(), Some(from));
        assert_eq!(t.step(&at(to.0 - 20.0, to.1, true, 0.1), &g, &c), vec![Act::WireMove(to.0 - 20.0, to.1)]);
        assert_eq!(
            t.step(&at(to.0 - 20.0, to.1, false, 0.2), &g, &c),
            vec![Act::Connect(from, PinRef { block: 2, output: false, exec: false, index: 0 })]
        );
        let mut t = LogicTouch::default();
        t.step(&at(fx, fy, true, 0.0), &g, &c);
        assert_eq!(t.step(&at(fx + 200.0, fy + 300.0, false, 0.1), &g, &c), vec![Act::WireCancel]);
        // two fingers: pinch zooms about their middle; a block drag in progress is let go first
        let mut t = LogicTouch::default();
        t.step(&at(450.0, 20.0, true, 0.0), &g, &c);
        t.step(&at(480.0, 20.0, true, 0.1), &g, &c);
        let pinch = TouchIn { pinch: true, pinch_delta: 1.2, center: (300.0, 300.0), down: true, inside: true, ..Default::default() };
        assert_eq!(t.step(&pinch, &g, &c), vec![Act::Drop(2), Act::Zoom(1.2, 300.0, 300.0)]);
        let pinch2 = TouchIn { center: (310.0, 300.0), pinch_delta: 1.0, ..pinch };
        assert_eq!(t.step(&pinch2, &g, &c), vec![Act::Pan(10.0, 0.0)]);
        assert!(t.step(&at(310.0, 300.0, true, 0.3), &g, &c).is_empty());
        assert!(t.step(&at(310.0, 300.0, false, 0.4), &g, &c).is_empty());
        assert!(!t.busy());
    }

    #[test]
    fn a_new_block_goes_beside_and_covers_nothing() {
        let g = two();
        // beside On Start (at 0, 0): Print (at 400) covers the first column at that height, so it goes lower down
        let (x, y) = place_beside(&g, 1, 3).unwrap();
        assert_eq!(x, BLOCK_W + 70.0);
        let h = HEAD_H + 3.0 * ROW + 6.0;
        for b in &g.blocks {
            let (bw, bh) = b.size();
            assert!(x + BLOCK_W <= b.x || b.x + bw <= x || y + h <= b.y || b.y + bh <= y, "covers block {}", b.id);
        }
        assert!(y > 0.0, "moved down past Print");
        assert_eq!(place_beside(&g, 99, 3), None);
    }

    #[test]
    fn a_recipe_goes_under_everything() {
        let g = two();
        let (x, y) = free_corner(&g).unwrap();
        let (x0, _, _, y1) = g.bounds().unwrap();
        assert_eq!((x, y), (x0, y1 + 40.0));
        assert!(g.blocks.iter().all(|b| b.y + b.size().1 < y));
        assert_eq!(free_corner(&Graph::default()), None);
    }

    #[test]
    fn choices_read_and_go_round() {
        let c = parse_choices("arrow keys~arrows|W A S D~wasd|both");
        assert_eq!(c[0], ("arrow keys".to_string(), "arrows".to_string()));
        assert_eq!(c[2], ("both".to_string(), "both".to_string()));
        assert_eq!(next_choice(&c, "arrows").as_deref(), Some("wasd"));
        assert_eq!(next_choice(&c, "both").as_deref(), Some("arrows"));
        assert_eq!(next_choice(&c, "nothing").as_deref(), Some("arrows"));
        assert_eq!(next_choice(&[], "x"), None);
        assert!(parse_choices("").is_empty());
    }

    #[test]
    fn a_graph_reads_from_inspect() {
        let a = crate::Answer {
            json: r#"{"ok":true,"data":{"nodes":[
              {"id":1,"type":"OnStart","arg":"","x":40,"y":40,"title":"On Start","color":4288151710,"badge":"Ready","sentence":"When the game starts.","execIn":false,"execOut":[""],"inputs":[],"outputs":[]},
              {"id":2,"type":"Print","arg":"","x":300,"y":40,"title":"Print","color":1,"badge":"Error","sentence":"Says something.","problem":"Nothing to say.","execIn":true,"execOut":[""],
               "inputs":[{"label":"Text","type":"Text","color":2,"wired":false,"value":"Hi","needed":false,"kind":"text"}],"outputs":[],
               "setting":{"kind":"key","shown":"Key: Space","hint":"key","editable":true}}],
              "exec":[{"from":1,"pin":0,"to":2}],"data":[],"issues":[{"severity":"error","node":2,"pin":0,"message":"Nothing to say."},{"severity":"warning","node":1,"pin":0,"message":"meh"}]}}"#
                .into(),
        };
        let g = read_graph(&a);
        assert_eq!(g.blocks.len(), 2);
        assert_eq!(g.blocks[0].title, "On Start");
        assert!(!g.blocks[0].exec_in && g.blocks[0].exec_out.len() == 1);
        let p = &g.blocks[1];
        assert_eq!((p.x, p.y, p.badge.as_str()), (300.0, 40.0, "Error"));
        assert_eq!(p.problem.as_deref(), Some("Nothing to say."));
        assert_eq!(p.inputs[0].value, "Hi");
        assert_eq!(p.setting.as_ref().map(|s| s.shown.as_str()), Some("Key: Space"));
        assert_eq!(g.wires, vec![Wire { exec: true, from: 1, pin: 0, to: 2, to_pin: 0 }]);
        assert_eq!(g.problems, vec!["Nothing to say.".to_string()]);
    }
}
