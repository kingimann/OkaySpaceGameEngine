//! 2D in the touch editor: the rules and the editor calls behind sprites with real pictures, tile maps painted by finger,
//! layers and drawing order, one-tap physics, snapping, the camera kept in the level and sprite sheet animation. Every change
//! is one step of the editor's undo, made by the engine's 2D calls (okay.h "2D in the touch editor") or its commands
//! (`component.set` for a flip, a layer, an animation's speed). The drawing is in `twod_screen`; the painting rules in
//! [`super::tilemap`]. What is here and not in the engine is plain data, tested on its own: the layers' names, the snap
//! steps, how a sprite sheet or a tile set is cut at first, which project files are pictures, a new picture's file name, a
//! PNG writer (stored, uncompressed blocks) and the starter pictures drawn by code. Written from the PNG specification (ISO/IEC
//! 15948: the signature, IHDR / IDAT / IEND chunks, CRC-32 over each chunk) and RFC 1950 / 1951 (a zlib stream of stored
//! deflate blocks with its Adler-32); our own code and our own pictures.

use super::fields::{self, Inspected, Value};
use super::tilemap::{self, Brush, Grid, Stroke};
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

// ---- PNG, by hand -------------------------------------------------------------------------------------------------------------

/// CRC-32 (the polynomial 0xEDB88320, reflected), as PNG chunks use.
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xFFFF_FFFFu32;
    for b in data {
        c ^= *b as u32;
        for _ in 0..8 {
            c = if c & 1 != 0 { 0xEDB8_8320 ^ (c >> 1) } else { c >> 1 };
        }
    }
    !c
}

/// Adler-32 (RFC 1950): the zlib stream's check.
pub fn adler32(data: &[u8]) -> u32 {
    let (mut a, mut b) = (1u32, 0u32);
    for chunk in data.chunks(5552) {
        for x in chunk {
            a += *x as u32;
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    (b << 16) | a
}

/// An RGBA picture (`w` x `h`, rows top to bottom) as a PNG file: 8-bit RGBA, no filter, the data in stored deflate blocks.
pub fn png_rgba(w: u32, h: u32, rgba: &[u8]) -> Vec<u8> {
    let mut raw = Vec::with_capacity((w as usize * 4 + 1) * h as usize);
    for row in rgba.chunks(w as usize * 4).take(h as usize) {
        raw.push(0); // filter: none
        raw.extend_from_slice(row);
    }
    let mut z = vec![0x78, 0x01];
    let blocks: Vec<&[u8]> = raw.chunks(65535).collect();
    for (i, b) in blocks.iter().enumerate() {
        z.push(if i + 1 == blocks.len() { 1 } else { 0 }); // BFINAL, BTYPE 00 (stored)
        let n = b.len() as u16;
        z.extend_from_slice(&n.to_le_bytes());
        z.extend_from_slice(&(!n).to_le_bytes());
        z.extend_from_slice(b);
    }
    if blocks.is_empty() {
        z.extend_from_slice(&[1, 0, 0, 0xFF, 0xFF]);
    }
    z.extend_from_slice(&adler32(&raw).to_be_bytes());
    let mut out = vec![0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A];
    let mut chunk = |kind: &[u8; 4], data: &[u8]| {
        out.extend_from_slice(&(data.len() as u32).to_be_bytes());
        let mut c = kind.to_vec();
        c.extend_from_slice(data);
        out.extend_from_slice(&c);
        out.extend_from_slice(&crc32(&c).to_be_bytes());
    };
    let mut ihdr = Vec::new();
    ihdr.extend_from_slice(&w.to_be_bytes());
    ihdr.extend_from_slice(&h.to_be_bytes());
    ihdr.extend_from_slice(&[8, 6, 0, 0, 0]); // 8 bits, RGBA, deflate, no filter method, no interlace
    chunk(b"IHDR", &ihdr);
    chunk(b"IDAT", &z);
    chunk(b"IEND", &[]);
    out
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
                let foot = y >= 13 && y <= 14 && ((x >= 3 + step / 2 && x <= 6 + step / 2) || (x >= 9 - step / 2 && x <= 12 - step / 2));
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
        let ok = std::fs::write(into.join("Starter Tiles.png"), png_rgba(tw, th, &tiles)).is_ok()
            && std::fs::write(into.join("Starter Hero.png"), png_rgba(hw, hh, &hero)).is_ok();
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
        let Some(e) = self.engine.as_mut() else { return };
        let cell = e.tilemap_cell_at(Some(&p.object), x, y);
        if let Some(c) = cell {
            if e.tilemap_paint_begin(Some(&p.object)).is_ok() {
                let mut s = Stroke::new(p.brush, p.tile);
                let changes = s.down(&p.grid, c);
                if !changes.is_empty() && e.tilemap_paint(&changes).is_ok() {
                    tilemap::apply(&mut p.grid, &changes);
                }
                p.stroke = Some(s);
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
            if let (Some(c), Some(s)) = (cell, p.stroke.as_mut()) {
                let changes = s.moved(&p.grid, c);
                if !changes.is_empty() && e.tilemap_paint(&changes).is_ok() {
                    tilemap::apply(&mut p.grid, &changes);
                }
            }
            p.cursor = cell;
        }
        self.twod.paint = Some(p);
        self.stale();
    }
    /// The finger lifted: the stroke is one undo step (a Box paints now; Pick takes the tile).
    pub fn paint_up(&mut self) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if let (Some(mut s), Some(e)) = (p.stroke.take(), self.engine.as_mut()) {
            let changes = s.up(&p.grid);
            if !changes.is_empty() && e.tilemap_paint(&changes).is_ok() {
                tilemap::apply(&mut p.grid, &changes);
            }
            let _ = e.tilemap_paint_end(true);
            if let Some(t) = s.picked.filter(|t| *t > 0) {
                p.tile = t;
                p.brush = Brush::Paint;
            }
        }
        self.twod.paint = Some(p);
        let _ = self.reload();
    }
    /// A second finger came down: the stroke is taken back.
    pub fn paint_cancel(&mut self) {
        let Some(mut p) = self.twod.paint.take() else { return };
        if p.stroke.take().is_some() {
            if let Some(e) = self.engine.as_mut() {
                let _ = e.tilemap_paint_end(false);
                if let Ok(t) = e.tilemap_tiles(Some(&p.object)) {
                    p.grid.tiles = t;
                }
            }
        }
        self.twod.paint = Some(p);
        self.stale();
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
                return;
            }
        }
        // the tile map is gone (undone): painting ends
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

/// A picture file's size from its header: PNG (IHDR's width and height) and BMP (the info header's) are read here; other
/// formats answer None and the caller starts from one frame or one tile (the person sets the numbers).
pub fn read_size(path: &str) -> Option<(i32, i32)> {
    let mut head = [0u8; 32];
    let n = {
        use std::io::Read;
        let mut f = std::fs::File::open(path).ok()?;
        f.read(&mut head).ok()?
    };
    let b = &head[..n];
    if b.len() >= 24 && b.starts_with(&[0x89, b'P', b'N', b'G']) {
        let w = u32::from_be_bytes([b[16], b[17], b[18], b[19]]) as i32;
        let h = u32::from_be_bytes([b[20], b[21], b[22], b[23]]) as i32;
        return (w > 0 && h > 0).then_some((w, h));
    }
    if b.len() >= 26 && b.starts_with(b"BM") {
        let w = i32::from_le_bytes([b[18], b[19], b[20], b[21]]);
        let h = i32::from_le_bytes([b[22], b[23], b[24], b[25]]).abs();
        return (w > 0 && h > 0).then_some((w, h));
    }
    None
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
    fn checks_match_their_specifications() {
        // CRC-32 of the empty IEND chunk's type, as every PNG ends with it; Adler-32 of "Wikipedia" (RFC 1950's algorithm)
        assert_eq!(crc32(b"IEND"), 0xAE42_6082);
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926); // the check value of this CRC
        assert_eq!(adler32(b"Wikipedia"), 0x11E6_0398);
        assert_eq!(adler32(b""), 1);
    }

    #[test]
    fn a_png_is_written_and_read_back() {
        let (w, h, px) = starter_hero();
        assert_eq!((w, h, px.len()), (64, 16, 64 * 16 * 4));
        let png = png_rgba(w, h, &px);
        assert!(png.starts_with(&[0x89, b'P', b'N', b'G', 0x0D, 0x0A, 0x1A, 0x0A]));
        assert!(png.ends_with(&[0, 0, 0, 0, b'I', b'E', b'N', b'D', 0xAE, 0x42, 0x60, 0x82]));
        // the IDAT data inflates (stored blocks) back to the filtered rows
        let at = png.windows(4).position(|c| c == b"IDAT").unwrap();
        let len = u32::from_be_bytes([png[at - 4], png[at - 3], png[at - 2], png[at - 1]]) as usize;
        let z = &png[at + 4..at + 4 + len];
        assert_eq!(&z[..2], &[0x78, 0x01]);
        let n = u16::from_le_bytes([z[3], z[4]]) as usize;
        assert_eq!(n, (64 * 4 + 1) * 16);
        assert_eq!(u16::from_le_bytes([z[5], z[6]]), !(n as u16));
        assert_eq!(&z[7..8], &[0]); // the first row's filter
        assert_eq!(&z[8..8 + 64 * 4], &px[..64 * 4]);
        let dir = std::env::temp_dir().join(format!("okay_twod_png_{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        let f = dir.join("hero.png");
        std::fs::write(&f, &png).unwrap();
        assert_eq!(read_size(&f.to_string_lossy()), Some((64, 16)));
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
}
