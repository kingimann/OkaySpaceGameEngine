//! [`Ui`]: a window drawn by OkayUI, the engine's own UI toolkit (okay_ui_* in okay.h).

use crate::{check, cstr, ffi, Error, Result};
use std::any::Any;
use std::os::raw::{c_float, c_int, c_void};
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};
use std::path::Path;

/// A window with OkayUI over it. Dropping it closes the window.
pub struct Ui {
    ptr: *mut ffi::okay_ui,
}

/// A text box's text, kept between frames: a fixed-size buffer OkayUI edits in place (okay_ui_input).
#[derive(Clone, Debug)]
pub struct TextBox {
    buf: Vec<u8>,
}

impl TextBox {
    /// An empty box that holds up to `cap - 1` bytes of UTF-8.
    pub fn new(cap: usize) -> TextBox {
        TextBox { buf: vec![0u8; cap.max(2)] }
    }
    /// A box holding `s` (cut to fit, at a whole character).
    pub fn with(cap: usize, s: &str) -> TextBox {
        let mut b = TextBox::new(cap);
        b.set(s);
        b
    }
    /// The text now.
    pub fn text(&self) -> String {
        let end = self.buf.iter().position(|&c| c == 0).unwrap_or(self.buf.len());
        String::from_utf8_lossy(&self.buf[..end]).into_owned()
    }
    pub fn set(&mut self, s: &str) {
        let mut n = s.len().min(self.buf.len() - 1);
        while n > 0 && !s.is_char_boundary(n) {
            n -= 1;
        }
        self.buf.iter_mut().for_each(|c| *c = 0);
        self.buf[..n].copy_from_slice(&s.as_bytes()[..n]);
    }
    pub fn clear(&mut self) {
        self.set("");
    }
    pub fn is_empty(&self) -> bool {
        self.buf[0] == 0
    }
}

/// One frame's drawing: the OkayUI calls a page makes. Only valid inside [`Ui::frame`].
pub struct Frame {
    /// The window's size in pixels this frame.
    pub width: f32,
    pub height: f32,
}

impl Ui {
    /// Open a window (None of a display: an error that says so).
    pub fn open(title: &str, width: i32, height: i32) -> Result<Ui> {
        let t = cstr(title);
        let ptr = unsafe { ffi::okay_ui_open(t.as_ptr(), width, height) };
        if ptr.is_null() {
            Err(Error::last(ffi::OKAY_ERR))
        } else {
            Ok(Ui { ptr })
        }
    }

    /// Draw one frame with `draw`. `Ok(false)` once the window was closed (nothing drawn). A panic in `draw` ends the frame
    /// and carries on after it (it never crosses into the engine).
    pub fn frame<F: FnMut(&mut Frame)>(&mut self, draw: F) -> Result<bool> {
        struct Ctx<F> {
            draw: F,
            panic: Option<Box<dyn Any + Send>>,
        }
        unsafe extern "C" fn tramp<F: FnMut(&mut Frame)>(_: *mut ffi::okay_ui, w: c_float, h: c_float, user: *mut c_void) {
            let ctx = &mut *(user as *mut Ctx<F>);
            if ctx.panic.is_some() {
                return;
            }
            let d = &mut ctx.draw;
            let mut f = Frame { width: w, height: h };
            if let Err(p) = catch_unwind(AssertUnwindSafe(|| d(&mut f))) {
                ctx.panic = Some(p);
            }
        }
        let mut ctx = Ctx { draw, panic: None };
        let r = unsafe { ffi::okay_ui_frame(self.ptr, Some(tramp::<F>), &mut ctx as *mut Ctx<F> as *mut c_void) };
        if let Some(p) = ctx.panic.take() {
            resume_unwind(p);
        }
        match r {
            1 => Ok(true),
            0 => Ok(false),
            code => Err(Error::last(code)),
        }
    }

    /// The last frame as a PNG file.
    pub fn save_png(&mut self, path: &Path) -> Result<()> {
        let p = cstr(&path.to_string_lossy());
        check(unsafe { ffi::okay_ui_save_png(self.ptr, p.as_ptr()) })
    }

    pub fn set_title(&mut self, title: &str) {
        let t = cstr(title);
        unsafe { ffi::okay_ui_set_title(self.ptr, t.as_ptr()) }
    }
}

impl Drop for Ui {
    fn drop(&mut self) {
        unsafe { ffi::okay_ui_close(self.ptr) }
    }
}

impl Frame {
    #[allow(clippy::too_many_arguments)]
    /// A panel filled with the design's colour over (x, y, w, h); `raised` uses the raised surface. `body` draws inside it.
    pub fn panel<F: FnOnce(&mut Frame)>(&mut self, id: &str, x: f32, y: f32, w: f32, h: f32, raised: bool, body: F) {
        let i = cstr(id);
        if unsafe { ffi::okay_ui_panel_begin(i.as_ptr(), x, y, w, h, raised as c_int) } == 1 {
            body(self);
        }
        unsafe { ffi::okay_ui_panel_end() };
    }
    /// A scrolling area `w` x `h` (0 = the rest of the panel).
    pub fn scroll<F: FnOnce(&mut Frame)>(&mut self, id: &str, w: f32, h: f32, body: F) {
        let i = cstr(id);
        if unsafe { ffi::okay_ui_child_begin(i.as_ptr(), w, h) } == 1 {
            body(self);
        }
        unsafe { ffi::okay_ui_child_end() };
    }
    /// Draw `body` with `id` pushed, so repeated labels ("Play" on every row) stay apart.
    pub fn with_id<F: FnOnce(&mut Frame)>(&mut self, id: i32, body: F) {
        unsafe { ffi::okay_ui_push_id(id) };
        body(self);
        unsafe { ffi::okay_ui_pop_id() };
    }
    pub fn text(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text(c.as_ptr()) }
    }
    pub fn text_dim(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text_dim(c.as_ptr()) }
    }
    pub fn text_wrapped(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_text_wrapped(c.as_ptr()) }
    }
    pub fn heading(&mut self, s: &str) {
        let c = cstr(s);
        unsafe { ffi::okay_ui_heading(c.as_ptr()) }
    }
    /// True when clicked.
    pub fn button(&mut self, label: &str) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_button(c.as_ptr()) == 1 }
    }
    /// A row that can be selected; true when clicked.
    pub fn selectable(&mut self, label: &str, selected: bool) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_selectable(c.as_ptr(), selected as c_int) == 1 }
    }
    pub fn same_line(&mut self) {
        unsafe { ffi::okay_ui_same_line() }
    }
    pub fn separator(&mut self) {
        unsafe { ffi::okay_ui_separator() }
    }
    pub fn spacing(&mut self, h: f32) {
        unsafe { ffi::okay_ui_spacing(h) }
    }

    /// Move the left edge right by `w` (a side margin) until [`Frame::unindent`].
    pub fn indent(&mut self, w: f32) {
        unsafe { ffi::okay_ui_indent(w) }
    }
    pub fn unindent(&mut self, w: f32) {
        unsafe { ffi::okay_ui_unindent(w) }
    }
    /// A button `w` x `h` (w < 0 = the whole width, 0 = fit the label); for touch, h >= 44. True when pressed.
    pub fn button_sized(&mut self, label: &str, w: f32, h: f32) -> bool {
        let c = cstr(label);
        unsafe { ffi::okay_ui_button_sized(c.as_ptr(), w, h) == 1 }
    }
    /// A card the width of the column: a picture `art_h` high (`art` = a game's scene path: its cover, else the launcher's
    /// no-cover art), the title, a small dimmed line and a full-width button. True when the button was pressed.
    pub fn card(&mut self, id: &str, title: &str, line: Option<&str>, art: Option<&str>, art_h: f32, button: Option<&str>) -> bool {
        let (i, t) = (cstr(id), cstr(title));
        let l = line.map(cstr);
        let a = art.map(cstr);
        let b = button.map(cstr);
        let p = |c: &Option<std::ffi::CString>| c.as_ref().map_or(std::ptr::null(), |c| c.as_ptr());
        unsafe { ffi::okay_ui_card(i.as_ptr(), t.as_ptr(), p(&l), p(&a), art_h, p(&b)) == 1 }
    }
    /// A text box the width of the column; `id` ("##email") keeps boxes apart, `hint` shows while it is empty and `password`
    /// shows dots. True on a frame the text changed.
    pub fn input(&mut self, id: &str, hint: &str, b: &mut TextBox, password: bool) -> bool {
        let (i, h) = (cstr(id), cstr(hint));
        let flags = if password { ffi::OKAY_UI_INPUT_PASSWORD } else { 0 };
        unsafe {
            ffi::okay_ui_input(i.as_ptr(), h.as_ptr(), b.buf.as_mut_ptr() as *mut std::os::raw::c_char, b.buf.len() as c_int, flags) == 1
        }
    }
    /// A row that can be selected, the column's width and `h` high, its text moved `indent` right. True when pressed.
    pub fn row(&mut self, label: &str, selected: bool, indent: f32, h: f32) -> bool {
        let l = cstr(label);
        unsafe { ffi::okay_ui_row(l.as_ptr(), selected as c_int, indent, h) == 1 }
    }
    /// A tick box; true on the frame it was pressed.
    pub fn checkbox(&mut self, label: &str, value: &mut bool) -> bool {
        let l = cstr(label);
        let mut v = *value as c_int;
        let changed = unsafe { ffi::okay_ui_checkbox(l.as_ptr(), &mut v) == 1 };
        *value = v != 0;
        changed
    }
    /// A row of tabs across the column, the `selected` one marked. The tab pressed, if any.
    pub fn tab_bar(&mut self, labels: &[&str], selected: usize) -> Option<usize> {
        let owned: Vec<std::ffi::CString> = labels.iter().map(|l| cstr(l)).collect();
        let ptrs: Vec<*const std::os::raw::c_char> = owned.iter().map(|c| c.as_ptr()).collect();
        let r = unsafe { ffi::okay_ui_tab_bar(ptrs.as_ptr(), ptrs.len() as c_int, selected as c_int) };
        if r >= 0 {
            Some(r as usize)
        } else {
            None
        }
    }
}
