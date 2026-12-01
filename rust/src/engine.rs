//! [`Engine`]: a scene that runs on the engine, in a window or headless, or the editor's state with no window
//! (okay_engine_* and okay_editor_open in okay.h). Objects, transforms and components are read and changed through the
//! engine's Automation commands ([`Engine::automation`]): the helpers below ([`Engine::position`], [`Engine::create_object`]
//! ...) are one call of a command each, never a second copy of what the command does.

use crate::{check, cstr, ffi, take, text, Error, Result};
use std::any::Any;
use std::os::raw::{c_float, c_int, c_void};
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};
use std::path::Path;

/// The answer of an Automation command: JSON text, read with the engine's own JSON reader (okay_json_number / okay_json_text).
#[derive(Debug, Clone, PartialEq)]
pub struct Answer {
    /// The JSON text: `{"ok":true,"data":{...}}` or `{"ok":false,"error":{"code":...,"message":...}}`.
    pub json: String,
}

impl Answer {
    /// The command did its job.
    pub fn ok(&self) -> bool {
        self.number("ok") == Some(1.0)
    }
    /// A number (or a boolean as 1 / 0) at `path`: keys and array indexes joined by '.' ("data.position.x").
    pub fn number(&self, path: &str) -> Option<f64> {
        let (j, p) = (cstr(&self.json), cstr(path));
        let mut v = 0.0f64;
        if unsafe { ffi::okay_json_number(j.as_ptr(), p.as_ptr(), &mut v) } == ffi::OKAY_OK {
            Some(v)
        } else {
            None
        }
    }
    /// A string's text at `path`, or any other value there as JSON text.
    pub fn text(&self, path: &str) -> Option<String> {
        let (j, p) = (cstr(&self.json), cstr(path));
        take(unsafe { ffi::okay_json_text(j.as_ptr(), p.as_ptr()) })
    }
    /// The x, y, z of a vector at `path` ("data.position").
    pub fn vec3(&self, path: &str) -> Option<[f32; 3]> {
        Some([
            self.number(&format!("{}.x", path))? as f32,
            self.number(&format!("{}.y", path))? as f32,
            self.number(&format!("{}.z", path))? as f32,
        ])
    }
    /// `Ok(self)` when the command did its job, else its error (code and message) as an [`Error`].
    pub fn into_result(self) -> Result<Answer> {
        if self.ok() {
            return Ok(self);
        }
        let code = match self.text("error.code").as_deref() {
            Some("not_found") => ffi::OKAY_ERR_NOT_FOUND,
            Some("invalid_params") | Some("ambiguous") => ffi::OKAY_ERR_ARGUMENT,
            Some("refused") | Some("unavailable") => ffi::OKAY_ERR_REFUSED,
            _ => ffi::OKAY_ERR,
        };
        Err(Error { code, message: self.text("error.message").unwrap_or_else(|| self.json.clone()) })
    }
}

/// A string as a JSON string literal (quotes, backslashes and control characters escaped, RFC 8259 section 7).
pub fn json_string(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    out.push('"');
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

fn vec3_json(v: [f32; 3]) -> String {
    format!("[{},{},{}]", v[0], v[1], v[2])
}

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

    /// The editor's state with no window: `project` (None = none) and `scene` (None = the project's own scene). Its
    /// Automation commands include the editor's (object.create, undo.undo, scene.save, prefab.*, vs.*...), each edit a step of
    /// the editor's undo history. Steps read input and draw; they do not play the scene.
    pub fn editor(project: Option<&Path>, scene: Option<&Path>) -> Result<Engine> {
        let p = project.map(|p| cstr(&p.to_string_lossy()));
        let s = scene.map(|s| cstr(&s.to_string_lossy()));
        let ptr = unsafe {
            ffi::okay_editor_open(p.as_ref().map_or(std::ptr::null(), |c| c.as_ptr()), s.as_ref().map_or(std::ptr::null(), |c| c.as_ptr()))
        };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Engine { ptr })
        }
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

    /// Replace the scene with a .okayscene file.
    pub fn load_scene(&mut self, path: &Path) -> Result<()> {
        let p = cstr(&path.to_string_lossy());
        check(unsafe { ffi::okay_engine_load_scene(self.ptr, p.as_ptr()) })
    }

    /// Replace the scene with an empty one (a game's empty scene gets a camera).
    pub fn empty_scene(&mut self, name: &str) -> Result<()> {
        let n = cstr(name);
        check(unsafe { ffi::okay_engine_empty_scene(self.ptr, n.as_ptr()) })
    }

    /// Run an Automation command by name on this scene, with JSON arguments ("" or "{}" for none). `Err` only when the
    /// arguments are not JSON; a command that failed answers `ok() == false` (see [`Answer::into_result`]).
    pub fn automation(&mut self, command: &str, args_json: &str) -> Result<Answer> {
        let c = cstr(command);
        let a = cstr(args_json);
        take(unsafe { ffi::okay_automation_run(self.ptr, c.as_ptr(), a.as_ptr()) })
            .map(|json| Answer { json })
            .ok_or_else(|| Error::last(ffi::OKAY_ERR_ARGUMENT))
    }

    /// The Automation commands this program knows, as a JSON array of names (`prefix` "scene." keeps those).
    pub fn automation_list(prefix: &str) -> String {
        let p = cstr(prefix);
        take(unsafe { ffi::okay_automation_list(p.as_ptr()) }).unwrap_or_else(|| "[]".to_string())
    }

    // ---- one Automation command each (an object is its id, its path "Parent/Child" or its name) ----

    /// The object's local position (transform.get).
    pub fn position(&mut self, object: &str) -> Result<[f32; 3]> {
        let a = self.automation("transform.get", &format!("{{\"object\":{}}}", json_string(object)))?.into_result()?;
        a.vec3("data.position").ok_or(Error { code: ffi::OKAY_ERR, message: a.json })
    }
    /// The object's local rotation in Euler degrees (transform.get).
    pub fn rotation(&mut self, object: &str) -> Result<[f32; 3]> {
        let a = self.automation("transform.get", &format!("{{\"object\":{}}}", json_string(object)))?.into_result()?;
        a.vec3("data.rotation").ok_or(Error { code: ffi::OKAY_ERR, message: a.json })
    }
    /// Set the object's local position (transform.set).
    pub fn set_position(&mut self, object: &str, xyz: [f32; 3]) -> Result<()> {
        self.automation("transform.set", &format!("{{\"object\":{},\"position\":{}}}", json_string(object), vec3_json(xyz)))?
            .into_result()
            .map(|_| ())
    }
    /// Set the object's local rotation in Euler degrees (transform.set).
    pub fn set_rotation(&mut self, object: &str, degrees: [f32; 3]) -> Result<()> {
        self.automation("transform.set", &format!("{{\"object\":{},\"rotation\":{}}}", json_string(object), vec3_json(degrees)))?
            .into_result()
            .map(|_| ())
    }
    /// Make an object (the editor's object.create: "empty", "cube", "sphere"...) and return its id. Needs [`Engine::editor`].
    pub fn create_object(&mut self, kind: &str, name: &str) -> Result<String> {
        let a = self
            .automation("object.create", &format!("{{\"kind\":{},\"name\":{}}}", json_string(kind), json_string(name)))?
            .into_result()?;
        a.text("data.id").ok_or(Error { code: ffi::OKAY_ERR, message: a.json })
    }
    /// Delete an object (the editor's object.delete). Needs [`Engine::editor`].
    pub fn delete_object(&mut self, object: &str) -> Result<()> {
        self.automation("object.delete", &format!("{{\"objects\":[{}]}}", json_string(object)))?.into_result().map(|_| ())
    }

    // ---- input and the frame loop (no Automation command covers these) ----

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

#[cfg(test)]
mod tests {
    use super::json_string;

    #[test]
    fn json_strings_are_escaped() {
        assert_eq!(json_string("Main Camera"), "\"Main Camera\"");
        assert_eq!(json_string("a\"b\\c\nd\u{1}"), "\"a\\\"b\\\\c\\nd\\u0001\"");
    }
}
