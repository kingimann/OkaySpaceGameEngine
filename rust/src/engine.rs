//! [`Engine`]: a scene that runs on the engine, in a window or headless (okay_engine_* in okay.h).

use crate::{check, cstr, ffi, take, text, Error, Result};
use std::any::Any;
use std::os::raw::{c_float, c_int, c_void};
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};
use std::path::Path;

/// An object in the engine's scene (its instance id). Copy it freely; a destroyed object's calls fail with NotFound.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct Object(pub u64);

/// The engine with one scene. Dropping it closes the window and frees the scene.
pub struct Engine {
    ptr: *mut ffi::okay_engine,
}

impl Engine {
    /// An engine with no window (tests, tools, servers). `width` x `height` is the size pictures are drawn at.
    pub fn headless(width: i32, height: i32) -> Result<Engine> {
        Self::create("OkaySpace", width, height, true)
    }

    /// An engine with a window of its own; the scene is drawn in it every step.
    pub fn window(title: &str, width: i32, height: i32) -> Result<Engine> {
        Self::create(title, width, height, false)
    }

    fn create(title: &str, width: i32, height: i32, headless: bool) -> Result<Engine> {
        let t = cstr(title);
        let desc = ffi::okay_engine_desc { title: t.as_ptr(), width, height, headless: headless as c_int };
        let ptr = unsafe { ffi::okay_engine_create(&desc) };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Engine { ptr })
        }
    }

    /// Replace the scene with a .okayscene file and start it.
    pub fn load_scene(&mut self, path: &Path) -> Result<()> {
        let p = cstr(&path.to_string_lossy());
        check(unsafe { ffi::okay_engine_load_scene(self.ptr, p.as_ptr()) })
    }

    /// Replace the scene with an empty one.
    pub fn empty_scene(&mut self, name: &str) -> Result<()> {
        let n = cstr(name);
        check(unsafe { ffi::okay_engine_empty_scene(self.ptr, n.as_ptr()) })
    }

    pub fn object_count(&self) -> usize {
        unsafe { ffi::okay_object_count(self.ptr) }.max(0) as usize
    }

    /// An object by name or path ("Parent/Child").
    pub fn find(&self, name_or_path: &str) -> Option<Object> {
        let n = cstr(name_or_path);
        match unsafe { ffi::okay_object_find(self.ptr, n.as_ptr()) } {
            0 => None,
            id => Some(Object(id)),
        }
    }

    pub fn create_object(&mut self, name: &str) -> Result<Object> {
        let n = cstr(name);
        match unsafe { ffi::okay_object_create(self.ptr, n.as_ptr()) } {
            0 => Err(Error::last(ffi::OKAY_ERR)),
            id => Ok(Object(id)),
        }
    }

    /// Destroy it at the end of the next step (as a game's Destroy).
    pub fn destroy(&mut self, obj: Object) -> Result<()> {
        check(unsafe { ffi::okay_object_destroy(self.ptr, obj.0) })
    }

    pub fn name(&self, obj: Object) -> Result<String> {
        let mut buf = vec![0u8; 128];
        loop {
            let n = unsafe { ffi::okay_object_name(self.ptr, obj.0, buf.as_mut_ptr() as *mut _, buf.len()) };
            if n < 0 {
                return Err(Error::last(ffi::OKAY_ERR_NOT_FOUND));
            }
            let n = n as usize;
            if n < buf.len() {
                buf.truncate(n);
                return Ok(String::from_utf8_lossy(&buf).into_owned());
            }
            buf = vec![0u8; n + 1];
        }
    }

    fn get3(&self, obj: Object, f: unsafe extern "C" fn(*mut ffi::okay_engine, u64, *mut c_float) -> c_int) -> Result<[f32; 3]> {
        let mut v = [0.0f32; 3];
        check(unsafe { f(self.ptr, obj.0, v.as_mut_ptr()) })?;
        Ok(v)
    }
    fn set3(
        &mut self,
        obj: Object,
        v: [f32; 3],
        f: unsafe extern "C" fn(*mut ffi::okay_engine, u64, *const c_float) -> c_int,
    ) -> Result<()> {
        check(unsafe { f(self.ptr, obj.0, v.as_ptr()) })
    }

    /// World position.
    pub fn position(&self, obj: Object) -> Result<[f32; 3]> {
        self.get3(obj, ffi::okay_object_get_position)
    }
    pub fn set_position(&mut self, obj: Object, xyz: [f32; 3]) -> Result<()> {
        self.set3(obj, xyz, ffi::okay_object_set_position)
    }
    /// World rotation as Euler angles in degrees.
    pub fn rotation(&self, obj: Object) -> Result<[f32; 3]> {
        self.get3(obj, ffi::okay_object_get_rotation)
    }
    pub fn set_rotation(&mut self, obj: Object, degrees: [f32; 3]) -> Result<()> {
        self.set3(obj, degrees, ffi::okay_object_set_rotation)
    }
    /// Local scale.
    pub fn scale(&self, obj: Object) -> Result<[f32; 3]> {
        self.get3(obj, ffi::okay_object_get_scale)
    }
    pub fn set_scale(&mut self, obj: Object, xyz: [f32; 3]) -> Result<()> {
        self.set3(obj, xyz, ffi::okay_object_set_scale)
    }

    /// Held this frame. Keys by name: "w", "space", "escape", "up", "shift", "f1"...
    pub fn key_held(&self, key: &str) -> bool {
        let k = cstr(key);
        unsafe { ffi::okay_key_held(self.ptr, k.as_ptr()) == 1 }
    }
    /// First frame down.
    pub fn key_pressed(&self, key: &str) -> bool {
        let k = cstr(key);
        unsafe { ffi::okay_key_pressed(self.ptr, k.as_ptr()) == 1 }
    }
    /// First frame up.
    pub fn key_released(&self, key: &str) -> bool {
        let k = cstr(key);
        unsafe { ffi::okay_key_released(self.ptr, k.as_ptr()) == 1 }
    }
    pub fn mouse_position(&self) -> (f32, f32) {
        let (mut x, mut y) = (0.0f32, 0.0f32);
        unsafe { ffi::okay_mouse_position(self.ptr, &mut x, &mut y) };
        (x, y)
    }
    /// 0 left, 1 right, 2 middle.
    pub fn mouse_button(&self, button: i32) -> bool {
        unsafe { ffi::okay_mouse_button(self.ptr, button) == 1 }
    }
    /// Headless: the keys held from the next step on (a window reads the real keyboard instead).
    pub fn set_keys(&mut self, keys: &[&str]) -> Result<()> {
        let k = cstr(&keys.join(" "));
        check(unsafe { ffi::okay_input_set_keys(self.ptr, k.as_ptr()) })
    }

    /// One frame (`dt` seconds; 0 = measured). `Ok(false)` once the window closed or the game asked to quit.
    pub fn step(&mut self, dt: f32) -> Result<bool> {
        match unsafe { ffi::okay_engine_step(self.ptr, dt) } {
            1 => Ok(true),
            0 => Ok(false),
            r => Err(Error::last(-r)),
        }
    }

    /// Run frames until `frame` returns false, the window closes or the game quits (`max_frames` > 0: at most that many).
    /// `frame` runs before each step with the last frame's time. Returns the frames run. A panic in `frame` stops the loop
    /// and carries on after it (it never crosses into the engine).
    pub fn run<F: FnMut(&mut Engine, f32) -> bool>(&mut self, max_frames: i32, frame: F) -> Result<i32> {
        struct Ctx<F> {
            engine: *mut Engine,
            frame: F,
            panic: Option<Box<dyn Any + Send>>,
        }
        unsafe extern "C" fn tramp<F: FnMut(&mut Engine, f32) -> bool>(_: *mut ffi::okay_engine, dt: c_float, user: *mut c_void) -> c_int {
            let ctx = &mut *(user as *mut Ctx<F>);
            let engine = &mut *ctx.engine;
            let f = &mut ctx.frame;
            match catch_unwind(AssertUnwindSafe(|| f(engine, dt))) {
                Ok(go_on) => go_on as c_int,
                Err(p) => {
                    ctx.panic = Some(p);
                    0
                }
            }
        }
        let mut ctx = Ctx { engine: self as *mut Engine, frame, panic: None };
        let ptr = self.ptr;
        let n = unsafe { ffi::okay_engine_run(ptr, Some(tramp::<F>), &mut ctx as *mut Ctx<F> as *mut c_void, max_frames) };
        if let Some(p) = ctx.panic.take() {
            resume_unwind(p);
        }
        if n < 0 {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(n)
        }
    }

    /// End the loop after this frame.
    pub fn quit(&mut self) {
        unsafe { ffi::okay_engine_quit(self.ptr) }
    }

    /// The scene drawn from its camera (software renderer) into a PNG file.
    pub fn capture_png(&mut self, path: &Path, width: i32, height: i32) -> Result<()> {
        let p = cstr(&path.to_string_lossy());
        check(unsafe { ffi::okay_engine_capture_png(self.ptr, p.as_ptr(), width, height) })
    }

    /// Run an Automation command by name on this scene, with JSON arguments ("" or "{}" for none). The answer is JSON text:
    /// `{"ok":true,"data":{...}}` or `{"ok":false,"error":{"code":...,"message":...}}`. `Err` only when the arguments are
    /// not JSON.
    pub fn automation(&mut self, command: &str, args_json: &str) -> Result<String> {
        let c = cstr(command);
        let a = cstr(args_json);
        take(unsafe { ffi::okay_automation_run(self.ptr, c.as_ptr(), a.as_ptr()) }).ok_or_else(|| Error::last(ffi::OKAY_ERR_ARGUMENT))
    }

    /// The Automation commands this program knows, as a JSON array of names (`prefix` "scene." keeps those).
    pub fn automation_list(prefix: &str) -> String {
        let p = cstr(prefix);
        take(unsafe { ffi::okay_automation_list(p.as_ptr()) }).unwrap_or_else(|| "[]".to_string())
    }

    /// The last error the engine reported (for a call that returned a plain value).
    pub fn last_error() -> String {
        text(unsafe { ffi::okay_last_error() })
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        unsafe { ffi::okay_engine_destroy(self.ptr) }
    }
}
