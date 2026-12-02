//! 2D in the touch editor: the rules and the editor calls behind sprites with real pictures, tile maps painted by finger,
//! layers and drawing order, one-tap physics, snapping, the camera kept in the level and sprite sheet animation. Every change
//! is one step of the editor's undo, made by the engine's 2D calls (okay.h "2D in the touch editor") or its commands
//! (`component.set` for a flip, a layer, an animation's speed). The drawing is in `twod_screen`; the painting rules in
//! [`super::tilemap`]. What is here and not in the engine is plain data, tested on its own: the layers' names, the snap
//! steps, how a sprite sheet or a tile set is cut at first, which project files are pictures, a new picture's file name and
//! the starter pictures drawn by code (written as PNG files by the engine's own writer, `okay_picture_write_png`). Our own code
//! and our own pictures.

use super::fields::{self, Inspected, Value};
use super::tilemap::{self, Brush, Grid, Stroke, Turn};
use super::EditorView;
use crate::{ffi, json_string, TileMapInfo};
use std::path::{Path, PathBuf};

// ---- plain data ---------------------------------------------------------------------------------------------------------------

/// The sorting layers the editor names (a SpriteRenderer's `sortingLayer`), back to front, and the tile maps' own row.
pub const LAYERS: [(i32, &str); 4] = [(-1, "Background"), (0, "Main"), (1, "Foreground"), (2, "Overlay")];
pub const TILE_MAPS: (i32, &str) = (ffi::OKAY_LAYER_TILE_MAPS, "Tile maps");

/// A sorting layer's name ("Layer 5" for one the editor does not name).
pub fn layer_name(layer: i32) -> String {
    LAYERS.iter().find(|l| l.0 == layer).map(|l| l.1.to_string()).unwrap_or_else(|| format!("Layer {}", layer))
}

// ---- named animation clips -------------------------------------------------------------------------------------------------

/// One named animation on a sprite sheet: a row of it, from a frame, for some frames (0 = to the end of the row).
#[derive(Clone, Debug, PartialEq)]
pub struct Clip {
    pub name: String,
    pub row: i32,
    pub first: i32,
    pub count: i32,
    pub fps: f32,
    pub looped: bool,
}

/// A sprite's clips and the one that plays when the game starts ("" = none: the whole sheet plays as before).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Clips {
    pub start: String,
    pub list: Vec<Clip>,
}

impl Clips {
    /// From the engine's text (okay.h okay_sprite_clips): the start clip, then a line a clip, tab apart.
    pub fn parse(text: &str) -> Clips {
        let mut lines = text.lines();
        let start = lines.next().unwrap_or("").to_string();
        let list = lines
            .filter_map(|l| {
                let f: Vec<&str> = l.split('\t').collect();
                (f.len() == 6).then(|| Clip {
                    name: f[0].to_string(),
                    row: f[1].parse().unwrap_or(0),
                    first: f[2].parse().unwrap_or(0),
                    count: f[3].parse().unwrap_or(0),
                    fps: f[4].parse().unwrap_or(8.0),
                    looped: f[5] == "1",
                })
            })
            .collect();
        Clips { start, list }
    }
    /// The engine's text again.
    pub fn to_text(&self) -> String {
        let mut t = format!("{}\n", self.start);
        for c in &self.list {
            t.push_str(&format!("{}\t{}\t{}\t{}\t{}\t{}\n", c.name, c.row, c.first, c.count, fields::fmt_num(c.fps as f64), c.looped as i32));
        }
        t
    }
    pub fn names(&self) -> Vec<&str> {
        self.list.iter().map(|c| c.name.as_str()).collect()
    }
}

/// The most letters in a clip's name.
pub const CLIP_NAME_MAX: usize = 40;
/// Names to offer first: the usual ones for a character.
pub const CLIP_NAME_IDEAS: [&str; 6] = ["idle", "run", "jump", "attack", "hurt", "fall"];

/// A clip's name as it will be kept (spaces at the ends cut), or why it cannot be used. `others` are the other clips' names.
pub fn check_clip_name(name: &str, others: &[&str]) -> std::result::Result<String, &'static str> {
    let n = name.trim();
    if n.is_empty() {
        return Err("Give the clip a name, like run or jump.");
    }
    if n.chars().count() > CLIP_NAME_MAX {
        return Err("A clip's name has up to 40 letters.");
    }
    if n.chars().any(|c| c == '"' || c.is_control()) {
        return Err("A clip's name has no quotes or tabs.");
    }
    if others.iter().any(|o| o.trim().eq_ignore_ascii_case(n)) {
        return Err("Another clip already has that name.");
    }
    Ok(n.to_string())
}

/// The first of the usual names that no clip has yet, else "clip 2", "clip 3" ...
pub fn suggest_clip_name(existing: &[&str]) -> String {
    let taken = |n: &str| existing.iter().any(|o| o.eq_ignore_ascii_case(n));
    if let Some(n) = CLIP_NAME_IDEAS.iter().find(|n| !taken(n)) {
        return n.to_string();
    }
    (2..).map(|i| format!("clip {}", i)).find(|n| !taken(n)).unwrap_or_default()
}

/// A clip kept on its sheet (`cols` x `rows` frames): its row and first frame inside it, a speed 0 to 120.
pub fn clip_fitted(c: &Clip, cols: i32, rows: i32) -> Clip {
    let first = c.first.clamp(0, (cols - 1).max(0));
    Clip { name: c.name.clone(), row: c.row.clamp(0, (rows - 1).max(0)), first, count: c.count.clamp(0, cols - first), fps: c.fps.clamp(0.0, 120.0), looped: c.looped }
}

/// How many frames a clip plays on a sheet `cols` across.
pub fn clip_frames(c: &Clip, cols: i32) -> i32 {
    let room = (cols - c.first.clamp(0, (cols - 1).max(0))).max(1);
    if c.count > 0 {
        c.count.min(room)
    } else {
        room
    }
}

/// A clip in plain words: "Row 1, frames 3 to 6, 8 a second".
pub fn clip_summary(c: &Clip, cols: i32) -> String {
    let n = clip_frames(c, cols);
    let frames = if n == 1 { format!("frame {}", c.first + 1) } else { format!("frames {} to {}", c.first + 1, c.first + n) };
    format!("Row {}, {}, {} a second", c.row + 1, frames, fields::fmt_num(c.fps as f64))
}

// ---- the tile maps' drawing order ----------------------------------------------------------------------------------------------

/// A tile map's place after a move one step `dir` (-1 back, 1 front) in a list of `len` kept back to front: None at the end.
pub fn map_move_target(len: usize, index: usize, dir: i32) -> Option<usize> {
    let t = index as i64 + dir.signum() as i64;
    (dir != 0 && index < len && t >= 0 && (t as usize) < len).then_some(t as usize)
}

/// The list after the move (what the engine's draw order becomes); false when it is already at that end.
pub fn move_map<T>(list: &mut [T], index: usize, dir: i32) -> bool {
    match map_move_target(list.len(), index, dir) {
        Some(t) => {
            list.swap(index, t);
            true
        }
        None => false,
    }
}

/// The snap steps a 2D scene offers: a whole tile, half of one, one pixel of a 16-pixel tile.
pub const SNAP_STEPS: [(&str, f64); 3] = [("Tile", 1.0), ("Half tile", 0.5), ("Pixel", 1.0 / 16.0)];

/// The snap step after `now` (round and round).
pub fn next_snap(now: f64) -> f64 {
    let i = SNAP_STEPS.iter().position(|s| (s.1 - now).abs() < 1e-6).map_or(0, |i| (i + 1) % SNAP_STEPS.len());
    SNAP_STEPS[i].1
}
/// The name of a snap step ("Tile", or the number).
pub fn snap_name(step: f64) -> String {
    SNAP_STEPS.iter().find(|s| (s.1 - step).abs() < 1e-6).map(|s| s.0.to_string()).unwrap_or_else(|| fields::fmt_num(step))
}

/// How a sprite sheet is cut at first: a strip of square frames across (or down), else one frame.
pub fn guess_frames(w: i32, h: i32) -> (i32, i32) {
    if w > h && h > 0 && w % h == 0 {
        (w / h, 1)
    } else if h > w && w > 0 && h % w == 0 {
        (1, h / w)
    } else {
        (1, 1)
    }
}

/// How a tile set is cut at first: square tiles of 16 pixels (32 for a big picture, 8 for a tiny one) when they fit
/// exactly, else the picture as one tile.
pub fn guess_tiles(w: i32, h: i32) -> (i32, i32) {
    for t in [16, 32, 8, 64] {
        if w >= t && h >= t && w % t == 0 && h % t == 0 && (t != 16 || w.max(h) <= 1024) {
            return (w / t, h / t);
        }
    }
    (1, 1)
}

/// The pixel rectangle (x, y, w, h) of tile `id` (1 = the top-left) in a picture `w` x `h` cut `cols` x `rows`.
pub fn tile_rect(w: i32, h: i32, cols: i32, rows: i32, id: i32) -> Option<(f32, f32, f32, f32)> {
    let (cols, rows) = (cols.max(1), rows.max(1));
    if id < 1 || id > cols * rows {
        return None;
    }
    let (cw, ch) = (w as f32 / cols as f32, h as f32 / rows as f32);
    Some((((id - 1) % cols) as f32 * cw, ((id - 1) / cols) as f32 * ch, cw, ch))
}

/// A picture file the engine reads (by its extension).
pub fn is_picture(p: &Path) -> bool {
    let e = p.extension().and_then(|e| e.to_str()).unwrap_or("").to_ascii_lowercase();
    matches!(e.as_str(), "png" | "jpg" | "jpeg" | "bmp" | "tga" | "gif" | "webp" | "psd")
}

/// The pictures in a project (its Assets folder, then the rest), project-relative with '/', sorted, at most `limit`;
/// hidden folders and the build and recovery folders are left out.
pub fn pictures_in(project: &Path, limit: usize) -> Vec<String> {
    let mut out = Vec::new();
    let mut todo = vec![project.to_path_buf()];
    while let Some(dir) = todo.pop() {
        let Ok(rd) = std::fs::read_dir(&dir) else { continue };
        let mut entries: Vec<_> = rd.flatten().map(|e| e.path()).collect();
        entries.sort();
        for p in entries {
            let name = p.file_name().and_then(|n| n.to_str()).unwrap_or("");
            if name.starts_with('.') {
                continue;
            }
            if p.is_dir() {
                if !matches!(name, "Build" | "Builds" | "Library" | "Temp" | "Recovery" | "Thumbnails") {
                    todo.push(p);
                }
            } else if is_picture(&p) {
                if let Ok(rel) = p.strip_prefix(project) {
                    out.push(rel.to_string_lossy().replace('\\', "/"));
                }
            }
        }
    }
    out.sort_by_key(|p| (!p.starts_with("Assets/"), p.to_ascii_lowercase()));
    out.truncate(limit);
    out
}

/// A free file name in `dir` for a picture called `name` ("photo.jpg", then "photo 2.jpg", ...).
pub fn free_name(dir: &Path, name: &str) -> PathBuf {
    let p = Path::new(name);
    let stem = p.file_stem().and_then(|s| s.to_str()).filter(|s| !s.is_empty()).unwrap_or("Picture");
    let ext = p.extension().and_then(|s| s.to_str()).unwrap_or("png");
    let first = dir.join(format!("{}.{}", stem, ext));
    if !first.exists() {
        return first;
    }
    (2..).map(|n| dir.join(format!("{} {}.{}", stem, n, ext))).find(|c| !c.exists()).unwrap_or(first)
}

// ---- the starter pictures (drawn here, ours) ----------------------------------------------------------------------------------

/// A small repeatable noise (0..1) for a pixel, so the starter tiles have texture.
fn noise(x: i32, y: i32, seed: u32) -> f32 {
    let mut h = (x as u32).wrapping_mul(374_761_393) ^ (y as u32).wrapping_mul(668_265_263) ^ seed.wrapping_mul(2_246_822_519);
    h = (h ^ (h >> 13)).wrapping_mul(1_274_126_177);
    ((h ^ (h >> 16)) & 0xFFFF) as f32 / 65535.0
}

fn put(img: &mut [u8], w: i32, x: i32, y: i32, c: [u8; 4]) {
    let i = ((y * w + x) * 4) as usize;
    img[i..i + 4].copy_from_slice(&c);
}

fn shade(c: [u8; 3], k: f32) -> [u8; 4] {
    let f = |v: u8| ((v as f32 * k).clamp(0.0, 255.0)) as u8;
    [f(c[0]), f(c[1]), f(c[2]), 255]
}

/// The starter tile set: 8 x 2 tiles of 16 pixels (grass on dirt, dirt, stone, brick, water, wood, sand, leaves; then ice,
/// metal, a crate, a cloud, lava, a coin block, a ladder, spikes), as RGBA.
pub fn starter_tiles() -> (u32, u32, Vec<u8>) {
    let (w, h) = (128, 32);
    let mut img = vec![0u8; (w * h * 4) as usize];
    for ty in 0..2 {
        for tx in 0..8 {
            let kind = ty * 8 + tx;
            for y in 0..16 {
                for x in 0..16 {
                    let n = noise(x + tx * 16, y + ty * 16, kind as u32 + 1);
                    let edge = x == 0 || y == 0 || x == 15 || y == 15;
                    let c: [u8; 4] = match kind {
                        0 if y < 4 => shade([86, 178, 72], 0.85 + 0.3 * n),
                        0 | 1 => shade([134, 92, 58], 0.8 + 0.35 * n),
                        2 => shade([128, 132, 140], if edge { 0.7 } else { 0.85 + 0.25 * n }),
                        3 => {
                            let row = y / 4;
                            let mortar = y % 4 == 3 || (x + if row % 2 == 0 { 0 } else { 8 }) % 16 == 15;
                            if mortar {
                                [200, 196, 186, 255]
                            } else {
                                shade([176, 74, 56], 0.85 + 0.25 * n)
                            }
                        }
                        4 => {
                            let wave = ((x as f32 * 0.8 + y as f32 * 0.3).sin() * 0.5 + 0.5) * 0.2;
                            let c = shade([52, 120, 210], 0.85 + wave + 0.1 * n);
                            [c[0], c[1], c[2], 220]
                        }
                        5 => shade([166, 116, 64], if y % 8 == 7 { 0.6 } else { 0.9 + 0.2 * n }),
                        6 => shade([226, 200, 128], 0.9 + 0.2 * n),
                        7 => shade([60, 140, 64], 0.7 + 0.5 * n),
                        8 => shade([186, 226, 245], if (x + y) % 7 == 0 { 1.12 } else { 0.95 + 0.08 * n }),
                        9 => shade([150, 160, 172], if edge || (x == 3 || x == 12) && (y == 3 || y == 12) { 0.65 } else { 1.0 }),
                        10 => {
                            let plank = x == y || x == 15 - y;
                            shade(
                                [180, 130, 72],
                                if edge {
                                    0.55
                                } else if plank {
                                    0.7
                                } else {
                                    0.95 + 0.1 * n
                                },
                            )
                        }
                        11 => {
                            let d = ((x as f32 - 7.5).powi(2) + (y as f32 - 9.0).powi(2)).sqrt();
                            if d < 6.5 || (y > 6 && y < 13 && x > 1 && x < 14) {
                                [248, 250, 255, 255]
                            } else {
                                [0, 0, 0, 0]
                            }
                        }
                        12 => shade([236, 90, 30], 0.75 + 0.5 * n),
                        13 => {
                            let r = (x as f32 - 7.5).abs().max((y as f32 - 7.5).abs());
                            if edge {
                                [150, 100, 20, 255]
                            } else if r < 3.5 {
                                [255, 236, 120, 255]
                            } else {
                                shade([236, 176, 40], 0.95 + 0.1 * n)
                            }
                        }
                        14 => {
                            if x == 2 || x == 13 || (y % 5 == 2 && x > 2 && x < 13) {
                                shade([150, 106, 60], 0.9 + 0.2 * n)
                            } else {
                                [0, 0, 0, 0]
                            }
                        }
                        _ => {
                            let spike = (x % 8) as f32;
                            let top = 15.0 - 2.0 * (4.0 - (spike - 3.5).abs()) * 1.8;
                            if y as f32 >= top {
                                shade([200, 204, 214], 0.8 + 0.3 * (1.0 - spike / 8.0))
                            } else {
                                [0, 0, 0, 0]
                            }
                        }
                    };
                    put(&mut img, w, tx * 16 + x, ty * 16 + y, c);
                }
            }
        }
    }
    (w as u32, h as u32, img)
}

/// The starter hero: a sprite sheet of 4 frames of 16 pixels (a round little walker, its feet stepping), as RGBA.
pub fn starter_hero() -> (u32, u32, Vec<u8>) {
    let (w, h) = (64, 16);
    let mut img = vec![0u8; (w * h * 4) as usize];
    for f in 0..4 {
        let bob = if f % 2 == 1 { 1 } else { 0 };
        for y in 0..16 {
            for x in 0..16 {
                let (fx, fy) = (x as f32 - 7.5, y as f32 - 7.0 - bob as f32);
                let body = (fx * fx) / 36.0 + (fy * fy) / 30.0 <= 1.0 && y < 13;
                let eye = (x == 9 || x == 11) && y == 5 + bob;
                // feet: left and right step in turn
                let step = [0, 2, 0, -2][f as usize];
                let foot =
                    (13..=14).contains(&y) && ((x >= 3 + step / 2 && x <= 6 + step / 2) || (x >= 9 - step / 2 && x <= 12 - step / 2));
                let c = if eye {
                    [20, 24, 40, 255]
                } else if body {
                    let light = 1.15 - 0.04 * (fx + fy).max(-4.0);
                    shade([70, 140, 235], light.min(1.3))
                } else if foot {
                    [40, 46, 70, 255]
                } else {
                    [0, 0, 0, 0]
                };
                put(&mut img, w, f * 16 + x, y, c);
            }
        }
    }
    (w as u32, h as u32, img)
}

// ---- the editor's 2D state --------------------------------------------------------------------------------------------------

/// What a picture is chosen for.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum PictureFor {
    /// A new sprite.
    #[default]
    NewSprite,
    /// The selected sprite's picture.
    Sprite,
    /// A new tile map's tile set.
    NewTileMap,
}

/// A panel over the editor (drawn by `twod_screen`).
#[derive(Clone, Debug, PartialEq)]
pub enum Panel2D {
    /// The project's pictures to choose from.
    Pictures(PictureFor, Vec<String>),
    /// How the chosen tile set is cut, before the tile map is made.
    TileSet { path: String, cols: i32, rows: i32 },
    /// The selected sprite's animation: frames across and down, how many, speed, loop.
    Animate { cols: i32, rows: i32, count: i32, fps: f32, looped: bool },
    /// One named clip of the selected sprite's animation (`index` None: a new one).
    Clip { index: Option<usize>, clip: Clip },
}

/// Painting a tile map.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Paint {
    /// The tile map's object id, its size and tile set, its picture's file (for the palette) and its cells.
    pub object: String,
    pub info: TileMapInfo,
    pub tileset: String,
    pub grid: Grid,
    pub brush: Brush,
    pub tile: i32,
    /// How the tile being painted is turned (tilemap::FLIP_H | FLIP_V | TRANSPOSE bits), and what the Turn tool does when tapped.
    pub turn: i32,
    pub action: Turn,
    /// The finger's stroke, and the cell under it (the brush's square shows there).
    pub stroke: Option<Stroke>,
    pub cursor: Option<(i32, i32)>,
}

/// The touch editor's 2D state.
#[derive(Clone, Debug, Default)]
pub struct TwoD {
    pub paint: Option<Paint>,
    pub panel: Option<Panel2D>,
    /// The layer list in Objects is open.
    pub layers_open: bool,
    /// The phone's photo picker: to ask on the next frame (what for), and waiting for its answer.
    pub want_photo: Option<PictureFor>,
    pub photo_for: Option<PictureFor>,
    /// The animation preview's start time (None: off).
    pub preview_t0: Option<f64>,
    /// The finger was down last frame (a stroke starts only where it went down).
    pub finger_down: bool,
}

/// A Part's property value on the inspected object.
pub fn prop<'a>(o: &'a Inspected, kind: &str, name: &str) -> Option<&'a Value> {
    o.parts.iter().find(|p| p.kind == kind && p.index == 0)?.props.iter().find(|p| p.schema.name == name).map(|p| &p.value)
}
pub fn prop_num(o: &Inspected, kind: &str, name: &str) -> Option<f64> {
    match prop(o, kind, name)? {
        Value::Numbers(v) => v.first().copied(),
        _ => None,
    }
}
pub fn prop_bool(o: &Inspected, kind: &str, name: &str) -> bool {
    matches!(prop(o, kind, name), Some(Value::Bool(true)))
}
pub fn prop_text(o: &Inspected, kind: &str, name: &str) -> String {
    match prop(o, kind, name) {
        Some(Value::Text(t)) => t.clone(),
        _ => String::new(),
    }
}
pub fn has_part(o: &Inspected, kind: &str) -> bool {
    o.parts.iter().any(|p| p.kind == kind)
}

impl EditorView {
    fn eng(&mut self) -> Option<&mut crate::Engine> {
        self.engine.as_mut()
    }

    /// After a 2D call: its outcome in words (an error's reason, else `done` as a note with Undo), and everything read again.
    fn after2d(&mut self, r: crate::Result<()>, done: &str) -> bool {
        let ok = r.is_ok();
        match r {
            Ok(()) => {
                if !done.is_empty() {
                    self.note2d(done);
                }
            }
            Err(e) => self.message = e.message,
        }
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
        ok
    }
    fn note2d(&mut self, text: &str) {
        self.message.clear();
        self.snack = Some(super::guide::Snack::new(text, true, self.last_now));
    }

    /// The selection is a sprite / a tile map.
    pub fn selected_sprite(&self) -> bool {
        self.inspected.as_ref().is_some_and(|o| has_part(o, "SpriteRenderer"))
    }
    pub fn selected_tilemap(&self) -> bool {
        self.inspected.as_ref().is_some_and(|o| has_part(o, "Tilemap"))
    }

    // ---- pictures ----

    /// Make a picture (a project file, or one from elsewhere: copied into Assets/Pictures first) into a new sprite, the
    /// selected sprite's picture, or a tile set (the cutting panel opens).
    pub fn use_picture(&mut self, file: &str, purpose: PictureFor) -> bool {
        let Some(name) = self.into_project(file) else { return false };
        match purpose {
            PictureFor::NewSprite => {
                let r = self.eng().map_or(Ok(()), |e| e.sprite_add_picture(&name));
                let label = Path::new(&name).file_stem().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default();
                self.after2d(r, &format!("Added {}. Drag its arrows to move it.", label))
            }
            PictureFor::Sprite => {
                let r = self.eng().map_or(Ok(()), |e| e.sprite_set_picture(None, &name));
                self.after2d(r, "Changed its picture.")
            }
            PictureFor::NewTileMap => {
                let (cols, rows) = self.picture_size(&name).map_or((1, 1), |(w, h)| guess_tiles(w, h));
                self.twod.panel = Some(Panel2D::TileSet { path: name, cols, rows });
                true
            }
        }
    }

    /// A picture's file as the project names it: inside the project, its path from the project folder; elsewhere (a photo
    /// from the phone), copied into Assets/Pictures under a free name. None (and the reason said) when that fails.
    pub fn into_project(&mut self, file: &str) -> Option<String> {
        let Some((_, dir)) = self.project.clone() else {
            if Path::new(file).is_absolute() {
                return Some(file.to_string()); // an empty scene: the picture where it is
            }
            self.message = "Make a project first (New project) to keep pictures in it.".into();
            return None;
        };
        let p = Path::new(file);
        let full = if p.is_absolute() { p.to_path_buf() } else { dir.join(p) };
        if let (Ok(a), Ok(b)) = (full.canonicalize(), dir.canonicalize()) {
            if let Ok(rel) = a.strip_prefix(&b) {
                return Some(rel.to_string_lossy().replace('\\', "/"));
            }
        }
        let into = dir.join("Assets").join("Pictures");
        let _ = std::fs::create_dir_all(&into);
        let name = p.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_else(|| "Picture.png".into());
        let to = free_name(&into, &name);
        match std::fs::copy(&full, &to) {
            Ok(_) => to.strip_prefix(&dir).ok().map(|r| r.to_string_lossy().replace('\\', "/")),
            Err(e) => {
                self.message = format!("Could not copy the picture into the project: {}", e);
                None
            }
        }
    }

    /// A picture's size in pixels from its header ([`read_size`]).
    pub fn picture_size(&self, name: &str) -> Option<(i32, i32)> {
        let full = self.picture_file(name);
        read_size(&full)
    }
    /// A project picture's file on this device.
    pub fn picture_file(&self, name: &str) -> String {
        match &self.project {
            Some((_, dir)) if !Path::new(name).is_absolute() => dir.join(name).to_string_lossy().into_owned(),
            _ => name.to_string(),
        }
    }

    /// Open the project's pictures to choose one for `purpose`.
    pub fn choose_picture(&mut self, purpose: PictureFor) {
        let list = self.project.as_ref().map(|(_, d)| pictures_in(d, 400)).unwrap_or_default();
        self.twod.panel = Some(Panel2D::Pictures(purpose, list));
    }

    /// Write the starter pictures (a tile set and a little walker's sprite sheet, drawn by code) into Assets/Pictures;
    /// the list shows them.
    pub fn make_starter_pictures(&mut self) -> bool {
        let Some((_, dir)) = self.project.clone() else {
            self.message = "Make a project first (New project) to keep pictures in it.".into();
            return false;
        };
        let into = dir.join("Assets").join("Pictures");
        let _ = std::fs::create_dir_all(&into);
        let (tw, th, tiles) = starter_tiles();
        let (hw, hh, hero) = starter_hero();
        let write = |name: &str, w: u32, h: u32, px: &[u8]| {
            crate::Engine::write_png(&into.join(name).to_string_lossy(), w as i32, h as i32, px).is_ok()
        };
        let ok = write("Starter Tiles.png", tw, th, &tiles) && write("Starter Hero.png", hw, hh, &hero);
        if !ok {
            self.message = "Could not write the starter pictures into the project.".into();
        }
        if let Some(Panel2D::Pictures(p, _)) = self.twod.panel.clone() {
            self.choose_picture(p);
        }
        ok
    }

    // ---- a sprite ----

    /// In front (`front`) of the next sprite, or behind it; `all` to the very front or back.
    pub fn order(&mut self, front: bool, all: bool) -> bool {
        let how = match (front, all) {
            (true, true) => ffi::OKAY_ORDER_FRONT,
            (true, false) => ffi::OKAY_ORDER_FORWARD,
            (false, true) => ffi::OKAY_ORDER_BACK,
            (false, false) => ffi::OKAY_ORDER_BACKWARD,
        };
        let r = self.eng().map_or(Ok(()), |e| e.sprite_order(None, how));
        self.after2d(r, if front { "Moved it in front." } else { "Moved it behind." })
    }
    /// Solid, falling, neither, or solid and still (ffi::OKAY_MAKE_*).
    pub fn make(&mut self, what: i32) -> bool {
        let done = match what {
            ffi::OKAY_MAKE_SOLID => "It is solid now: things stop at it.",
            ffi::OKAY_MAKE_FALL => "It falls now: gravity pulls it down when you play.",
            ffi::OKAY_MAKE_NOT_SOLID => "It is not solid any more.",
            _ => "It stays where it is now.",
        };
        let r = self.eng().map_or(Ok(()), |e| e.sprite_make(None, what));
        self.after2d(r, done)
    }
    /// Mirror the sprite left-right (`x`) or up-down.
    pub fn flip(&mut self, x: bool) -> bool {
        let Some(o) = self.inspected.clone() else { return false };
        let name = if x { "flipX" } else { "flipY" };
        let on = !prop_bool(&o, "SpriteRenderer", name);
        self.set_property(&format!("SpriteRenderer.{}", name), if on { "true" } else { "false" })
    }
    /// Put the sprite on another sorting layer.
    pub fn set_layer(&mut self, layer: i32) -> bool {
        self.set_property("SpriteRenderer.sortingLayer", &layer.to_string())
    }
    /// The sprite's layer now.
    pub fn sprite_layer(&self) -> Option<i32> {
        self.inspected.as_ref().and_then(|o| prop_num(o, "SpriteRenderer", "sortingLayer")).map(|v| v as i32)
    }

    // ---- animation ----

    /// Open the animation panel for the selected sprite: its animation now, or a guess from its picture's shape.
    pub fn open_animation(&mut self) {
        let Some(o) = self.inspected.clone() else { return };
        let tex = prop_text(&o, "SpriteRenderer", "texture");
        if tex.is_empty() {
            self.message = "Give it a picture first: a sprite sheet with the frames side by side.".into();
            return;
        }
        let panel = if has_part(&o, "SpriteAnimator") && prop_num(&o, "SpriteAnimator", "atlasColumns").unwrap_or(0.0) > 0.0 {
            Panel2D::Animate {
                cols: prop_num(&o, "SpriteAnimator", "atlasColumns").unwrap_or(1.0) as i32,
                rows: prop_num(&o, "SpriteAnimator", "atlasRows").unwrap_or(1.0) as i32,
                count: prop_num(&o, "SpriteAnimator", "atlasCount").unwrap_or(0.0) as i32,
                fps: prop_num(&o, "SpriteAnimator", "fps").unwrap_or(8.0) as f32,
                looped: prop_bool(&o, "SpriteAnimator", "loop"),
            }
        } else {
            let (cols, rows) = self.picture_size(&tex).map_or((1, 1), |(w, h)| guess_frames(w, h));
            Panel2D::Animate { cols, rows, count: 0, fps: 8.0, looped: true }
        };
        self.twod.panel = Some(panel);
        self.twod.preview_t0 = Some(self.last_now);
    }
    /// Apply the animation panel's values (one undo step each change).
    pub fn animate(&mut self, cols: i32, rows: i32, count: i32, fps: f32, looped: bool) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.sprite_animate(None, cols, rows, count, fps, looped));
        self.after2d(r, "")
    }
    /// The preview's clock: the editor's picture shows each animation's frame at this time (None: off).
    pub fn preview_tick(&mut self, now: f64) {
        let t = self.twod.preview_t0.map(|t0| (now - t0).max(0.0) as f32);
        if let Some(e) = self.engine.as_mut() {
            e.view_preview(t);
        }
        if t.is_some() {
            self.stale();
        }
    }

    // ---- layers ----

    /// A layer's switches (hidden, locked).
    pub fn layer_flags(&mut self, layer: i32) -> (bool, bool) {
        let f = self.eng().map_or(0, |e| e.view_layer(layer, None));
        (f & ffi::OKAY_LAYER_HIDDEN != 0, f & ffi::OKAY_LAYER_LOCKED != 0)
    }
    pub fn set_layer_flags(&mut self, layer: i32, hidden: bool, locked: bool) {
        let f = if hidden { ffi::OKAY_LAYER_HIDDEN } else { 0 } | if locked { ffi::OKAY_LAYER_LOCKED } else { 0 };
        if let Some(e) = self.engine.as_mut() {
            e.view_layer(layer, Some(f));
        }
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
    }

    /// The selected sprite's animation clips.
    pub fn clips_now(&mut self) -> Clips {
        self.eng().and_then(|e| e.sprite_clips(None).ok()).map(|t| Clips::parse(&t)).unwrap_or_default()
    }
    /// Keep these clips on the selected sprite (one undo step); the reason is said when the engine refuses.
    pub fn set_clips(&mut self, clips: &Clips) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.sprite_set_clips(None, &clips.to_text()));
        self.after2d(r, "")
    }
    /// The selected sprite sheet's size in frames: (across, down).
    pub fn sheet_frames(&self) -> (i32, i32) {
        let Some(o) = self.inspected.as_ref() else { return (1, 1) };
        (
            prop_num(o, "SpriteAnimator", "atlasColumns").unwrap_or(1.0).max(1.0) as i32,
            prop_num(o, "SpriteAnimator", "atlasRows").unwrap_or(1.0).max(1.0) as i32,
        )
    }
    /// Open one clip for editing (None: a new one, named from the usual names).
    pub fn open_clip(&mut self, index: Option<usize>) {
        let clips = self.clips_now();
        let clip = index.and_then(|i| clips.list.get(i).cloned()).unwrap_or_else(|| Clip {
            name: suggest_clip_name(&clips.names()),
            row: 0,
            first: 0,
            count: 0,
            fps: 8.0,
            looped: true,
        });
        self.fields.insert("clipname".into(), crate::ui::TextBox::with(64, &clip.name));
        self.twod.panel = Some(Panel2D::Clip { index, clip });
        self.twod.preview_t0 = Some(self.last_now);
    }
    /// Save the clip being edited (a new one is added); false (the reason said) when its name cannot be used.
    pub fn save_clip(&mut self, index: Option<usize>, clip: &Clip) -> bool {
        let mut clips = self.clips_now();
        let others: Vec<&str> = clips.list.iter().enumerate().filter(|(i, _)| Some(*i) != index).map(|(_, c)| c.name.as_str()).collect();
        let name = match check_clip_name(&clip.name, &others) {
            Ok(n) => n,
            Err(why) => {
                self.message = why.into();
                return false;
            }
        };
        let (cols, rows) = self.sheet_frames();
        let mut kept = clip_fitted(clip, cols, rows);
        kept.name = name;
        match index.filter(|i| *i < clips.list.len()) {
            Some(i) => {
                if clips.start == clips.list[i].name {
                    clips.start = kept.name.clone();
                }
                clips.list[i] = kept;
            }
            None => clips.list.push(kept),
        }
        self.set_clips(&clips)
    }
    /// Take a clip away (the start clip goes with it).
    pub fn delete_clip(&mut self, index: usize) -> bool {
        let mut clips = self.clips_now();
        if index >= clips.list.len() {
            return false;
        }
        let gone = clips.list.remove(index);
        if clips.start == gone.name {
            clips.start.clear();
        }
        self.set_clips(&clips)
    }
    /// Choose the clip that plays when the game starts (None: none).
    pub fn set_start_clip(&mut self, name: Option<&str>) -> bool {
        let mut clips = self.clips_now();
        clips.start = name.unwrap_or("").to_string();
        self.set_clips(&clips)
    }

    // ---- tile map order ----

    /// The scene's tile maps, back to front: (object id, name, hidden here).
    pub fn tile_maps(&mut self) -> Vec<(String, String, bool)> {
        self.eng().map(|e| e.tilemap_list()).unwrap_or_default()
    }
    /// Draw a tile map one place further back (-1) or front (1).
    pub fn move_tile_map(&mut self, id: &str, dir: i32) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.tilemap_order(Some(id), dir));
        self.after2d(r, if dir > 0 { "Moved the tile map forward." } else { "Moved the tile map back." })
    }
    /// Hide or show one tile map while editing (the game always shows it).
    pub fn hide_tile_map(&mut self, id: &str, hidden: bool) {
        if let Some(e) = self.engine.as_mut() {
            e.tilemap_hidden(Some(id), Some(hidden));
        }
        if let Err(e) = self.reload() {
            self.message = e.message;
        }
    }

    // ---- tile maps ----

    /// A new tile map (24 x 12 tiles) cut from `tileset` into `cols` x `rows`; painting starts on it.
    pub fn add_tilemap(&mut self, tileset: Option<&str>, cols: i32, rows: i32) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.tilemap_add(tileset, cols, rows, 24, 12));
        let ok = self.after2d(r, "Added a tile map. Pick a tile and paint with your finger.");
        if ok {
            self.paint_start();
        }
        ok
    }
    /// Start painting the selected tile map.
    pub fn paint_start(&mut self) -> bool {
        let Some(o) = self.inspected.clone().filter(|o| has_part(o, "Tilemap")) else {
            self.message = "Tap a tile map first.".into();
            return false;
        };
        let tileset = prop_text(&o, "Tilemap", "tileset");
        let Some(e) = self.engine.as_mut() else { return false };
        let (Ok(info), Ok(tiles)) = (e.tilemap_info(Some(&o.id)), e.tilemap_tiles(Some(&o.id))) else { return false };
        self.twod.paint = Some(Paint {
            object: o.id.clone(),
            info,
            tileset,
            grid: Grid::new(info.width, info.height, tiles),
            brush: Brush::Paint,
            tile: 1,
            turn: 0,
            action: Turn::Right,
            stroke: None,
            cursor: None,
        });
        self.twod.panel = None;
        true
    }
    /// Stop painting (a stroke still going is kept).
    pub fn paint_stop(&mut self) {
        self.paint_up();
        self.twod.paint = None;
        self.stale();
    }
    /// The finger went down on picture point (x, y): the stroke starts there.
    pub fn paint_down(&mut self, x: f32, y: f32) {
        let Some(mut p) = self.twod.paint.take() else { return };
        let Some(e) = self.engine.as_mut() else {
            self.twod.paint = Some(p);
            return;
        };
        let cell = e.tilemap_cell_at(Some(&p.object), x, y);
        if let Some(c) = cell {
            if e.tilemap_paint_begin(Some(&p.object)).is_ok() {
                let mut s = Stroke::new(p.brush, tilemap::with_turn(p.tile, p.turn));
                s.turn = p.action;
                let changes = s.down(&p.grid, c);
                let said = push_changes(e, &mut p, &mut s, changes);
                p.stroke = Some(s);
                if let Some(m) = said {
                    self.message = m;
                }
            }
        }
        p.cursor = cell;
        self.twod.paint = Some(p);
        self.stale();
    }
    /// The finger moved to picture point (x, y).
    pub fn paint_move(&mut self, x: f32, y: f32) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if let Some(e) = self.engine.as_mut() {
            let cell = e.tilemap_cell_at(Some(&p.object), x, y);
            if let (Some(c), Some(mut s)) = (cell, p.stroke.take()) {
                let changes = s.moved(&p.grid, c);
                let said = push_changes(e, &mut p, &mut s, changes);
                p.stroke = Some(s);
                if let Some(m) = said {
                    self.message = m;
                }
            }
            // after a grow the cell under the finger has new numbers
            p.cursor = e.tilemap_cell_at(Some(&p.object), x, y);
        }
        self.twod.paint = Some(p);
        self.stale();
    }
    /// The finger lifted: the stroke is one undo step (a Box paints now; Pick takes the tile and its turn).
    pub fn paint_up(&mut self) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if let (Some(mut s), Some(e)) = (p.stroke.take(), self.engine.as_mut()) {
            let changes = s.up(&p.grid);
            let said = push_changes(e, &mut p, &mut s, changes);
            let _ = e.tilemap_paint_end(true);
            if let Some(m) = said {
                self.message = m;
            }
            if let Some(v) = s.picked.filter(|v| tilemap::tile_id(*v) > 0) {
                p.tile = tilemap::tile_id(v);
                p.turn = tilemap::tile_turn(v);
                p.brush = Brush::Paint;
            }
        }
        self.twod.paint = Some(p);
        let _ = self.reload();
    }
    /// A second finger came down: the stroke is taken back (the map's size too).
    pub fn paint_cancel(&mut self) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if p.stroke.take().is_some() {
            if let Some(e) = self.engine.as_mut() {
                let _ = e.tilemap_paint_end(false);
                if let (Ok(info), Ok(t)) = (e.tilemap_info(Some(&p.object)), e.tilemap_tiles(Some(&p.object))) {
                    p.info = info;
                    p.grid = Grid::new(info.width, info.height, t);
                }
            }
        }
        self.twod.paint = Some(p);
        self.stale();
    }
    /// Turn the tile being painted (and choose what the Turn tool does).
    pub fn paint_turn(&mut self, how: Turn) {
        if let Some(p) = self.twod.paint.as_mut() {
            p.action = how;
            p.turn = how.apply(p.turn);
        }
    }
    /// The brush's square (or the Box) on the picture: its quad's corners.
    pub fn paint_cursor_quad(&mut self) -> Option<[f32; 8]> {
        let p = self.twod.paint.as_ref()?;
        let (a, b) = p.stroke.as_ref().and_then(|s| s.preview()).or(p.cursor.map(|c| (c, c)))?;
        let object = p.object.clone();
        self.engine.as_mut()?.tilemap_cell_quad(Some(&object), a, b)
    }
    /// After Undo or Redo while painting: the cells read again.
    pub fn paint_refresh(&mut self) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if let Some(e) = self.engine.as_mut() {
            if let (Ok(info), Ok(t)) = (e.tilemap_info(Some(&p.object)), e.tilemap_tiles(Some(&p.object))) {
                p.info = info;
                p.grid = Grid::new(info.width, info.height, t);
                self.twod.paint = Some(p);
            }
        }
        // else the tile map is gone (undone): painting ends
    }
    /// A new size for the selected tile map (tiles kept).
    pub fn tilemap_resize(&mut self, width: i32, height: i32) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.tilemap_resize(None, width, height));
        let ok = self.after2d(r, "");
        self.paint_refresh();
        ok
    }
    /// The selected tile map's size in tiles.
    pub fn tilemap_size(&mut self) -> Option<(i32, i32)> {
        let id = self.selected.clone()?;
        self.eng()?.tilemap_info(Some(&id)).ok().map(|i| (i.width, i.height))
    }

    // ---- the scene ----

    /// The game camera kept inside the level, or free.
    pub fn camera_bounds(&mut self, on: bool) -> bool {
        let r = self.eng().map_or(Ok(()), |e| e.camera2d_bounds(on));
        self.after2d(r, if on { "The camera stays inside the level now." } else { "The camera follows freely now." })
    }
    /// The game camera is kept inside the level now.
    pub fn camera_bounded(&mut self) -> bool {
        let Ok(a) = self.run("scene.find", "{\"component\":\"CameraFollow\"}") else { return false };
        let Some(id) = a.text("data.objects.0.id") else { return false };
        self.run("component.get", &format!("{{\"object\":{},\"path\":\"CameraFollow.keepInside\"}}", json_string(&id)))
            .ok()
            .and_then(|g| g.number("data.value"))
            == Some(1.0)
    }
    /// The snap step (editor.tools' grid step), and a new one.
    pub fn snap_step(&mut self) -> f64 {
        self.run("editor.tools", "{}").ok().and_then(|a| a.number("data.snapSize")).unwrap_or(1.0)
    }
    pub fn set_snap_step(&mut self, step: f64) {
        if self.run("editor.tools", &format!("{{\"snapSize\":{}}}", fields::fmt_num(step))).is_ok() {
            self.message = format!("Snap step: {}.", snap_name(step));
            self.stale();
        }
    }
}

/// Paint the changes into the stroke now, growing the tile map first when they reach past its edge (inside the stroke, so one
/// Undo takes back both). What the grid, the cells the stroke remembers and the changes hold moves with the map. Returns
/// a sentence when the map could not grow (it has 1024 tiles each way at most); the cells outside are then left out.
fn push_changes(e: &mut crate::Engine, p: &mut Paint, s: &mut Stroke, mut changes: Vec<(i32, i32, i32)>) -> Option<String> {
    let mut said = None;
    if !changes.is_empty() {
        let cells: Vec<(i32, i32)> = changes.iter().map(|c| (c.0, c.1)).collect();
        match tilemap::grow_for(p.grid.width, p.grid.height, &cells) {
            Some(g) if !g.none() => {
                if e.tilemap_grow(Some(&p.object), g.left, g.down, g.right, g.up).is_ok() {
                    p.grid = p.grid.grown(g);
                    p.info.width = p.grid.width;
                    p.info.height = p.grid.height;
                    s.shifted(g);
                    for c in changes.iter_mut() {
                        c.0 += g.left;
                        c.1 += g.down;
                    }
                } else {
                    changes.retain(|c| p.grid.inside(c.0, c.1));
                }
            }
            Some(_) => {}
            None => {
                changes.retain(|c| p.grid.inside(c.0, c.1));
                said = Some("A tile map has up to 1024 tiles across and down.".to_string());
            }
        }
    }
    if !changes.is_empty() && e.tilemap_paint(&changes).is_ok() {
        tilemap::apply(&mut p.grid, &changes);
    }
    said
}

/// A picture file's size from its header (any format the engine reads: its own decoder's header read).
pub fn read_size(path: &str) -> Option<(i32, i32)> {
    crate::Engine::picture_size(path)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layers_and_snap_steps_have_plain_names() {
        assert_eq!(layer_name(-1), "Background");
        assert_eq!(layer_name(0), "Main");
        assert_eq!(layer_name(7), "Layer 7");
        assert_eq!(next_snap(1.0), 0.5);
        assert_eq!(next_snap(0.5), 1.0 / 16.0);
        assert_eq!(next_snap(1.0 / 16.0), 1.0);
        assert_eq!(next_snap(0.3), 1.0);
        assert_eq!(snap_name(0.5), "Half tile");
        assert_eq!(snap_name(0.25), "0.25");
    }

    #[test]
    fn sheets_and_tile_sets_are_cut_by_their_shape() {
        assert_eq!(guess_frames(64, 16), (4, 1)); // a strip of square frames
        assert_eq!(guess_frames(16, 48), (1, 3));
        assert_eq!(guess_frames(30, 20), (1, 1));
        assert_eq!(guess_frames(16, 16), (1, 1));
        assert_eq!(guess_tiles(128, 32), (8, 2)); // 16-pixel tiles
        assert_eq!(guess_tiles(2048, 2048), (64, 64)); // a big one: 32-pixel tiles
        assert_eq!(guess_tiles(24, 8), (3, 1)); // 8-pixel tiles
        assert_eq!(guess_tiles(100, 30), (1, 1));
        assert_eq!(tile_rect(128, 32, 8, 2, 1), Some((0.0, 0.0, 16.0, 16.0)));
        assert_eq!(tile_rect(128, 32, 8, 2, 10), Some((16.0, 16.0, 16.0, 16.0)));
        assert_eq!(tile_rect(128, 32, 8, 2, 0), None);
        assert_eq!(tile_rect(128, 32, 8, 2, 17), None);
    }

    #[test]
    fn the_starter_pictures_are_written_and_read_back() {
        let (w, h, px) = starter_hero();
        assert_eq!((w, h, px.len()), (64, 16, 64 * 16 * 4));
        let dir = std::env::temp_dir().join(format!("okay_twod_png_{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        let f = dir.join("hero.png");
        crate::Engine::write_png(&f.to_string_lossy(), w as i32, h as i32, &px).unwrap();
        assert_eq!(read_size(&f.to_string_lossy()), Some((64, 16)));
        assert!(crate::Engine::write_png(&f.to_string_lossy(), 64, 17, &px).is_err()); // fewer pixels than the size
        assert_eq!(read_size(&dir.join("none.png").to_string_lossy()), None);
        let (tw, th, tiles) = starter_tiles();
        assert_eq!(guess_tiles(tw as i32, th as i32), (8, 2));
        assert!(tiles.chunks(4).any(|p| p[3] == 0) && tiles.chunks(4).any(|p| p[3] == 255)); // see-through tiles and solid ones
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn project_pictures_and_free_names() {
        let dir = std::env::temp_dir().join(format!("okay_twod_pics_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        for p in ["Assets/Pictures/b.png", "Assets/a.JPG", "art/c.bmp", ".hidden/d.png", "Build/e.png", "Assets/notes.txt"] {
            let f = dir.join(p);
            std::fs::create_dir_all(f.parent().unwrap()).unwrap();
            std::fs::write(&f, b"x").unwrap();
        }
        assert_eq!(pictures_in(&dir, 10), ["Assets/a.JPG", "Assets/Pictures/b.png", "art/c.bmp"]);
        assert_eq!(pictures_in(&dir, 1).len(), 1);
        let pics = dir.join("Assets/Pictures");
        assert_eq!(free_name(&pics, "photo.jpg"), pics.join("photo.jpg"));
        assert_eq!(free_name(&pics, "b.png"), pics.join("b 2.png"));
        assert_eq!(free_name(&pics, ""), pics.join("Picture.png"));
        assert!(is_picture(Path::new("x.WebP")) && !is_picture(Path::new("x.txt")));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn clip_names_are_checked_in_plain_words() {
        assert_eq!(check_clip_name("  run ", &[]), Ok("run".to_string()));
        assert!(check_clip_name("", &[]).is_err());
        assert!(check_clip_name("   ", &[]).is_err());
        assert!(check_clip_name(&"x".repeat(41), &[]).is_err());
        assert!(check_clip_name(&"x".repeat(40), &[]).is_ok());
        assert!(check_clip_name("say \"hi\"", &[]).is_err());
        assert!(check_clip_name("a\tb", &[]).is_err());
        // the same name in any case is the same name
        assert_eq!(check_clip_name("Run", &["idle", "run"]), Err("Another clip already has that name."));
        assert!(check_clip_name("jump", &["idle", "run"]).is_ok());
        // the usual names first, then numbered ones
        assert_eq!(suggest_clip_name(&[]), "idle");
        assert_eq!(suggest_clip_name(&["idle"]), "run");
        assert_eq!(suggest_clip_name(&["Idle", "run", "jump"]), "attack");
        assert_eq!(suggest_clip_name(&CLIP_NAME_IDEAS), "clip 2");
        let mut many: Vec<&str> = CLIP_NAME_IDEAS.to_vec();
        many.push("clip 2");
        assert_eq!(suggest_clip_name(&many), "clip 3");
    }

    #[test]
    fn clips_go_to_the_engine_as_text_and_back() {
        let c = Clips {
            start: "idle".into(),
            list: vec![
                Clip { name: "idle".into(), row: 0, first: 0, count: 2, fps: 4.0, looped: true },
                Clip { name: "run fast".into(), row: 1, first: 2, count: 0, fps: 12.5, looped: false },
            ],
        };
        let t = c.to_text();
        assert_eq!(t, "idle\nidle\t0\t0\t2\t4\t1\nrun fast\t1\t2\t0\t12.5\t0\n");
        assert_eq!(Clips::parse(&t), c);
        assert_eq!(Clips::parse("\n"), Clips::default());
        assert_eq!(Clips::parse(""), Clips::default());
        assert_eq!(Clips::parse("run\nbad line\n").list.len(), 0); // a line that is not six things is left out
        assert_eq!(c.names(), vec!["idle", "run fast"]);
    }

    #[test]
    fn a_clip_stays_on_its_sheet() {
        let c = Clip { name: "run".into(), row: 5, first: 9, count: 20, fps: 500.0, looped: true };
        let f = clip_fitted(&c, 4, 2);
        assert_eq!((f.row, f.first, f.count, f.fps), (1, 3, 1, 120.0));
        let g = clip_fitted(&Clip { row: -1, first: -2, count: -3, fps: -1.0, ..c.clone() }, 4, 2);
        assert_eq!((g.row, g.first, g.count, g.fps), (0, 0, 0, 0.0));
        // how many frames play: all of the row's rest when the count is 0, never more than the row has
        assert_eq!(clip_frames(&Clip { first: 1, count: 0, ..c.clone() }, 4), 3);
        assert_eq!(clip_frames(&Clip { first: 1, count: 2, ..c.clone() }, 4), 2);
        assert_eq!(clip_frames(&Clip { first: 3, count: 9, ..c.clone() }, 4), 1);
        assert_eq!(clip_summary(&Clip { name: "idle".into(), row: 0, first: 0, count: 4, fps: 8.0, looped: true }, 4), "Row 1, frames 1 to 4, 8 a second");
        assert_eq!(clip_summary(&Clip { name: "hit".into(), row: 1, first: 2, count: 1, fps: 6.0, looped: false }, 4), "Row 2, frame 3, 6 a second");
    }

    #[test]
    fn tile_maps_move_one_place_at_a_time() {
        assert_eq!(map_move_target(3, 1, 1), Some(2));
        assert_eq!(map_move_target(3, 1, -1), Some(0));
        assert_eq!(map_move_target(3, 2, 1), None); // already at the front
        assert_eq!(map_move_target(3, 0, -1), None); // already at the back
        assert_eq!(map_move_target(3, 7, 1), None);
        assert_eq!(map_move_target(3, 1, 0), None);
        let mut l = vec!["ground", "trees", "sky"];
        assert!(move_map(&mut l, 0, 1));
        assert_eq!(l, vec!["trees", "ground", "sky"]);
        assert!(move_map(&mut l, 2, -1));
        assert_eq!(l, vec!["trees", "sky", "ground"]);
        assert!(!move_map(&mut l, 2, 1));
        assert!(!move_map(&mut l[..1], 0, -1));
        assert_eq!(l, vec!["trees", "sky", "ground"]);
    }
}
