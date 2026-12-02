//! The touch editor's 2D calls on an [`Engine`] from `Engine::editor` (okay.h "2D in the touch editor",
//! engine/src/CApi/Editor2D.cpp): a picture made into a sprite, drawing order, one-tap physics, a sprite sheet animated, the
//! animation preview, the layers' switches, tile maps (added, read, painted by strokes, resized) and the game camera kept in
//! the level. Each change is one step of the editor's undo. `object` None is the selection. Written from the C header.

use super::Engine;
use crate::{check, cstr, ffi, Error, Result};
use std::ffi::CString;
use std::os::raw::{c_char, c_int};

/// A tile map's size in tiles and how its tile set picture is cut.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct TileMapInfo {
    pub width: i32,
    pub height: i32,
    pub columns: i32,
    pub rows: i32,
    pub tile_size: f32,
}

fn obj(object: Option<&str>) -> Option<CString> {
    object.map(cstr)
}
fn ptr(c: &Option<CString>) -> *const c_char {
    c.as_ref().map_or(std::ptr::null(), |c| c.as_ptr())
}

impl Engine {
    /// A picture file's size in pixels from its header (any format the engine reads).
    pub fn picture_size(path: &str) -> Option<(i32, i32)> {
        let p = cstr(path);
        let (mut w, mut h) = (0 as c_int, 0 as c_int);
        (unsafe { ffi::okay_picture_size(p.as_ptr(), &mut w, &mut h) } == 1).then_some((w, h))
    }
    /// RGBA pixels (`width` x `height`, rows top to bottom) written as a PNG file by the engine's own writer.
    pub fn write_png(path: &str, width: i32, height: i32, rgba: &[u8]) -> Result<()> {
        if rgba.len() < (width.max(0) as usize) * (height.max(0) as usize) * 4 {
            return Err(Error { code: ffi::OKAY_ERR_ARGUMENT, message: "fewer pixels than the size says".into() });
        }
        let p = cstr(path);
        check(unsafe { ffi::okay_picture_write_png(p.as_ptr(), width, height, rgba.as_ptr()) })
    }
    /// A new sprite showing `picture` (a project file or a full path) where the camera looks; it is selected.
    pub fn sprite_add_picture(&mut self, picture: &str) -> Result<()> {
        let p = cstr(picture);
        check(unsafe { ffi::okay_sprite_add_picture(self.ptr, p.as_ptr()) })
    }
    /// Give a sprite another picture.
    pub fn sprite_set_picture(&mut self, object: Option<&str>, picture: &str) -> Result<()> {
        let (o, p) = (obj(object), cstr(picture));
        check(unsafe { ffi::okay_sprite_set_picture(self.ptr, ptr(&o), p.as_ptr()) })
    }
    /// Drawing order inside its layer (ffi::OKAY_ORDER_*).
    pub fn sprite_order(&mut self, object: Option<&str>, how: c_int) -> Result<()> {
        let o = obj(object);
        check(unsafe { ffi::okay_sprite_order(self.ptr, ptr(&o), how) })
    }
    /// Solid, falling, neither, or solid and still (ffi::OKAY_MAKE_*).
    pub fn sprite_make(&mut self, object: Option<&str>, what: c_int) -> Result<()> {
        let o = obj(object);
        check(unsafe { ffi::okay_sprite_make(self.ptr, ptr(&o), what) })
    }
    /// Play the sprite's picture as a sheet of `columns` x `rows` frames (`columns` 0: stop animating).
    pub fn sprite_animate(&mut self, object: Option<&str>, columns: i32, rows: i32, count: i32, fps: f32, looped: bool) -> Result<()> {
        let o = obj(object);
        check(unsafe { ffi::okay_sprite_animate(self.ptr, ptr(&o), columns, rows, count, fps, looped as c_int) })
    }
    /// The animation preview's clock (None: off).
    pub fn view_preview(&mut self, seconds: Option<f32>) {
        unsafe { ffi::okay_view_preview(self.ptr, seconds.unwrap_or(-1.0)) };
    }
    /// A layer's switches (ffi::OKAY_LAYER_HIDDEN | ffi::OKAY_LAYER_LOCKED): set them (Some) or read them (None).
    pub fn view_layer(&mut self, layer: i32, flags: Option<i32>) -> i32 {
        unsafe { ffi::okay_view_layer(self.ptr, layer, flags.unwrap_or(-1)) }.max(0)
    }
    /// A tile map `width` x `height` cut from `tileset` (None: coloured tiles) into `columns` x `rows`; it is selected.
    pub fn tilemap_add(&mut self, tileset: Option<&str>, columns: i32, rows: i32, width: i32, height: i32) -> Result<()> {
        let t = obj(tileset);
        check(unsafe { ffi::okay_tilemap_add(self.ptr, ptr(&t), columns, rows, width, height) })
    }
    pub fn tilemap_info(&mut self, object: Option<&str>) -> Result<TileMapInfo> {
        let o = obj(object);
        let mut out = [0 as c_int; 4];
        let mut ts = 0.0f32;
        check(unsafe { ffi::okay_tilemap_info(self.ptr, ptr(&o), out.as_mut_ptr(), &mut ts) })?;
        Ok(TileMapInfo { width: out[0], height: out[1], columns: out[2], rows: out[3], tile_size: ts })
    }
    /// The tiles, row 0 at the bottom (0 = empty).
    pub fn tilemap_tiles(&mut self, object: Option<&str>) -> Result<Vec<i32>> {
        let o = obj(object);
        let n = unsafe { ffi::okay_tilemap_tiles(self.ptr, ptr(&o), std::ptr::null_mut(), 0) };
        if n < 0 {
            return Err(Error::last(ffi::OKAY_ERR));
        }
        let mut v = vec![0 as c_int; n as usize];
        let m = unsafe { ffi::okay_tilemap_tiles(self.ptr, ptr(&o), v.as_mut_ptr(), n) };
        v.truncate(m.clamp(0, n) as usize);
        Ok(v)
    }
    /// The cell under picture point (x, y) (it may be off the map).
    pub fn tilemap_cell_at(&mut self, object: Option<&str>, x: f32, y: f32) -> Option<(i32, i32)> {
        let o = obj(object);
        let mut out = [0 as c_int; 2];
        (unsafe { ffi::okay_tilemap_cell_at(self.ptr, ptr(&o), x, y, out.as_mut_ptr()) } == ffi::OKAY_OK).then_some((out[0], out[1]))
    }
    /// The picture quad of the cells (x0, y0) to (x1, y1): bottom-left, bottom-right, top-right, top-left.
    pub fn tilemap_cell_quad(&mut self, object: Option<&str>, a: (i32, i32), b: (i32, i32)) -> Option<[f32; 8]> {
        let o = obj(object);
        let mut q = [0.0f32; 8];
        (unsafe { ffi::okay_tilemap_cell_quad(self.ptr, ptr(&o), a.0, a.1, b.0, b.1, q.as_mut_ptr()) } == ffi::OKAY_OK).then_some(q)
    }
    pub fn tilemap_paint_begin(&mut self, object: Option<&str>) -> Result<()> {
        let o = obj(object);
        check(unsafe { ffi::okay_tilemap_paint_begin(self.ptr, ptr(&o)) })
    }
    /// Paint (x, y, tile) cells into the stroke: how many changed.
    pub fn tilemap_paint(&mut self, cells: &[(i32, i32, i32)]) -> Result<usize> {
        let flat: Vec<c_int> = cells.iter().flat_map(|c| [c.0, c.1, c.2]).collect();
        let n = unsafe { ffi::okay_tilemap_paint(self.ptr, flat.as_ptr(), cells.len() as c_int) };
        if n < 0 {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(n as usize)
        }
    }
    /// End the stroke: `keep` makes it one undo step, else the cells go back.
    pub fn tilemap_paint_end(&mut self, keep: bool) -> Result<()> {
        check(unsafe { ffi::okay_tilemap_paint_end(self.ptr, keep as c_int) })
    }
    pub fn tilemap_resize(&mut self, object: Option<&str>, width: i32, height: i32) -> Result<()> {
        let o = obj(object);
        check(unsafe { ffi::okay_tilemap_resize(self.ptr, ptr(&o), width, height) })
    }
    /// The game camera kept inside the level (or free again).
    pub fn camera2d_bounds(&mut self, on: bool) -> Result<()> {
        check(unsafe { ffi::okay_camera2d_bounds(self.ptr, on as c_int) })
    }
}
